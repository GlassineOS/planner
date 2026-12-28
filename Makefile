# SPDX-License-Identifier: GPL-2.0-or-later
# glassine-planner: the pen-first planner (spec 001).
# Needs a C11 compiler, pkg-config, cairo, pango and GlassineOS/ui (glassine-ui) for the drawing;
# wayland-client, wayland-protocols, xkbcommon (the keyboard in text mode), gio-2.0 (the person's store, GlassineOS/pim) and
# libglassine-handwriting (the pen interface, its writing regions) for the program.
#
# GlassineOS/ui: test/ui.sh finds a checkout ($GLASSINE_UI, ../ui, else a clone); it is built and
# installed into out/ui-stage. UI_SYSTEM=1 uses an installed glassine-ui instead.
# libglassine-handwriting: installed (glassine-handwriting-dev), or HW_DIR=a GlassineOS/handwriting
# checkout whose client/ is built into out/hw.
#
#   make check        the core tests and the offscreen renders (out/renders)
#   make check-pim    the planner against a running glassine-pim (test/pim.sh starts one, in alpine)
#   make check-speed  what a layout costs: the caches, and a big synthetic store inside a CPU-time bound (also part of check)
#   make check-search the planner's search client against a stand-in service on a private bus (test/search.sh)

CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-override-init -Wno-missing-field-initializers -Werror=implicit-function-declaration
LDLIBS += -lm
PREFIX ?= /usr
DESTDIR ?=

O := out
CORE := i18n store ics tz rrule grid tfile editor settle content lanes hold rewrap journal ask place
CORE_OBJ := $(CORE:%=$(O)/%.o)
# the part of the core that doesn't use GlassineOS/ui (test_pim in a container without it)
BASE := i18n store ics tz rrule settle content lanes hold rewrap journal ask place
BASE_OBJ := $(BASE:%=$(O)/%.o)
FLEX_OBJ := $(O)/grid.o $(O)/tfile.o $(O)/editor.o
SCREEN := look view frame regions
SCREEN_OBJ := $(SCREEN:%=$(O)/%.o)

ifeq ($(UI_SYSTEM),1)
UI_DEP :=
UI_ENV :=
UI_RPATH :=
else
UI_DIR = $(shell sh test/ui.sh)
UI_STAGE := $(CURDIR)/$(O)/ui-stage
UI_DEP := $(UI_STAGE)/lib/pkgconfig/glassine-ui.pc
UI_ENV := PKG_CONFIG_PATH=$(UI_STAGE)/lib/pkgconfig
UI_RPATH := -Wl,-rpath,$(UI_STAGE)/lib
endif
SCREEN_PKGS := glassine-ui pangocairo
SCREEN_CFLAGS = $(shell $(UI_ENV) $(PKG_CONFIG) --cflags $(SCREEN_PKGS))
SCREEN_LIBS = $(shell $(UI_ENV) $(PKG_CONFIG) --libs $(SCREEN_PKGS))

CORE_LIBS = $(SCREEN_LIBS) $(UI_RPATH)

ifneq ($(HW_DIR),)
HW_CFLAGS := -I$(HW_DIR)/client
HW_LIBS := -L$(CURDIR)/$(O)/hw -lglassine-handwriting -Wl,-rpath,$(CURDIR)/$(O)/hw
HW_DEP := $(O)/hw/libglassine-handwriting.so
else
HW_CFLAGS :=
HW_LIBS := -lglassine-handwriting
HW_DEP :=
endif

WL_PROTO := $(shell $(PKG_CONFIG) --variable=pkgdatadir wayland-protocols 2>/dev/null)
WL_PKGS := wayland-client xkbcommon
PIM_PKGS := gio-2.0
PIM_CFLAGS = $(shell $(PKG_CONFIG) --cflags $(PIM_PKGS))
PIM_LIBS = $(shell $(PKG_CONFIG) --libs $(PIM_PKGS))
# protocols/: GlassineOS/protocols' (the panel's pen preview), as the compositor has them
PROTOS := stable/xdg-shell/xdg-shell.xml stable/tablet/tablet-v2.xml unstable/text-input/text-input-unstable-v3.xml \
	staging/fractional-scale/fractional-scale-v1.xml stable/viewporter/viewporter.xml unstable/xdg-output/xdg-output-unstable-v1.xml \
	protocols/glassine-ink-v1.xml
PROTO_NAMES := $(basename $(notdir $(PROTOS)))
PROTO_C := $(PROTO_NAMES:%=$(O)/proto/%-protocol.c)
PROTO_H := $(PROTO_NAMES:%=$(O)/proto/%-client-protocol.h)

all: $(O)/glassine-planner

$(O):
	mkdir -p $@

$(BASE_OBJ): $(O)/%.o: src/%.c src/*.h | $(O)
	$(CC) $(CFLAGS) -c -o $@ $<

# grid and editor use GlassineOS/ui's layout and arranging (glassine-ui-flex.h): what links
# the whole core links glassine-ui (CORE_LIBS)
$(FLEX_OBJ): $(O)/%.o: src/%.c src/*.h $(UI_DEP) | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -c -o $@ $<

$(SCREEN_OBJ): $(O)/%.o: src/%.c src/*.h src/jview.inc $(UI_DEP) | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -c -o $@ $<

# GlassineOS/ui, staged
$(CURDIR)/$(O)/ui-stage/lib/pkgconfig/glassine-ui.pc:
	$(MAKE) -s -C "$(UI_DIR)" install O=$(CURDIR)/$(O)/ui-build PREFIX=$(CURDIR)/$(O)/ui-stage >/dev/null

# libglassine-handwriting from a checkout
$(O)/hw/libglassine-handwriting.so: | $(O)
	$(MAKE) -s -C "$(HW_DIR)/client" O=$(CURDIR)/$(O)/hw $(CURDIR)/$(O)/hw/libglassine-handwriting.so

$(O)/proto/%-protocol.c $(O)/proto/%-client-protocol.h: | $(O)
	mkdir -p $(O)/proto
	x=$$(for p in $(PROTOS); do case $$p in */$*.xml) if [ -f $$p ]; then echo $$p; else echo $(WL_PROTO)/$$p; fi;; esac; done); \
	wayland-scanner client-header $$x $(O)/proto/$*-client-protocol.h && \
	wayland-scanner private-code $$x $(O)/proto/$*-protocol.c

$(O)/wl.o: src/wl.c src/*.h $(PROTO_H) $(UI_DEP) $(HW_DEP) | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) $(HW_CFLAGS) -I$(O)/proto $(shell $(PKG_CONFIG) --cflags $(WL_PKGS)) -c -o $@ $<

# the seat's keyboard, pointer and touch as its capabilities come and go
$(O)/seat.o: src/seat.c src/seat.h | $(O)
	$(CC) $(CFLAGS) $(shell $(PKG_CONFIG) --cflags wayland-client) -c -o $@ $<

$(O)/pim.o: src/pim.c src/pim.h src/store.h | $(O)
	$(CC) $(CFLAGS) $(PIM_CFLAGS) -c -o $@ $<

# the search service's client (ask.h): the bus calls, in a thread of their own
$(O)/askbus.o: src/askbus.c src/ask.h src/store.h | $(O)
	$(CC) $(CFLAGS) $(PIM_CFLAGS) -c -o $@ $<

$(O)/glassine-planner: $(O)/wl.o $(O)/seat.o $(O)/pim.o $(O)/askbus.o $(PROTO_C) $(SCREEN_OBJ) $(CORE_OBJ) | $(O)
	$(CC) $(CFLAGS) -I$(O)/proto -o $@ $(O)/wl.o $(O)/seat.o $(O)/pim.o $(O)/askbus.o $(PROTO_C) $(SCREEN_OBJ) $(CORE_OBJ) \
	    $(SCREEN_LIBS) $(HW_LIBS) $(shell $(PKG_CONFIG) --libs $(WL_PKGS)) $(PIM_LIBS) $(LDLIBS) $(UI_RPATH)

# the planner as a client of the person's store: needs glassine-pim on the session bus
$(O)/test_pim: test/test_pim.c $(O)/pim.o $(BASE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(PIM_CFLAGS) -o $@ $< $(O)/pim.o $(BASE_OBJ) $(PIM_LIBS) $(LDLIBS)

# its queue without a store (part of check)
$(O)/test_pimq: test/test_pimq.c src/pim.c $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -Wno-unused-function $(PIM_CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(SCREEN_OBJ) $(CORE_OBJ) $(PIM_LIBS) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

# an object made elsewhere, changed here, differs in the change alone (part of check)
$(O)/test_keep: test/test_keep.c src/pim.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -Wno-unused-function $(PIM_CFLAGS) -o $@ $< $(CORE_OBJ) $(PIM_LIBS) $(LDLIBS) $(CORE_LIBS)

# what a start takes (test/pim-bench.sh; not part of check)
$(O)/bench_pim: test/bench_pim.c $(O)/pim.o $(CORE_OBJ) | $(O)
	$(CC) $(CFLAGS) $(PIM_CFLAGS) -o $@ $< $(O)/pim.o $(CORE_OBJ) $(PIM_LIBS) $(LDLIBS) $(CORE_LIBS)

check-pim: $(O)/test_pim
	./$(O)/test_pim

$(O)/sample.o: test/sample.c test/sample.h src/store.h | $(O)
	$(CC) $(CFLAGS) -c -o $@ $<

# (holds src/i18n.c itself)
$(O)/test_i18n: test/test_i18n.c src/i18n.c src/i18n.h test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $<

$(O)/test_tz: test/test_tz.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_rrule: test/test_rrule.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_repeat: test/test_repeat.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_calendars: test/test_calendars.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_settle: test/test_settle.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_lanes: test/test_lanes.c $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_content: test/test_content.c $(CORE_OBJ) $(PROTO_H) test/t.h | $(O)
	$(CC) $(CFLAGS) -I$(O)/proto -o $@ $< $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_store: test/test_store.c $(O)/sample.o $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(O)/sample.o $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_journal: test/test_journal.c $(O)/sample.o $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(O)/sample.o $(CORE_OBJ) $(LDLIBS) $(CORE_LIBS)

$(O)/test_frame: test/test_frame.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_regions: test/test_regions.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_view: test/test_view.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_jview: test/test_jview.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_popup: test/test_popup.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_editor: test/test_editor.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_outside: test/test_outside.c test/outside.h $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

# Ask's note, question, documents and rules (no bus)
$(O)/test_ask: test/test_ask.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

# the client against the service: absent (part of check), or against a stand-in on a private bus (test/search.sh)
$(O)/test_askbus: test/test_askbus.c $(O)/askbus.o $(O)/sample.o $(BASE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(PIM_CFLAGS) -o $@ $< $(O)/askbus.o $(O)/sample.o $(BASE_OBJ) $(PIM_LIBS) $(LDLIBS)

check-search: $(O)/test_askbus
	./$(O)/test_askbus bus

# what a layout costs (the outside words kept, the store's lookups, a layout of a big store inside a bound of CPU time)
$(O)/test_speed: test/test_speed.c $(O)/sample.o $(O)/synth.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h test/synth.h test/outside.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(O)/synth.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

check-speed: $(O)/test_speed
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_speed

# the seat's objects against a compositor in the test's process that makes a gone capability's objects inert (part of check)
$(O)/test_seat: test/test_seat.c test/seat_stub.c test/seat_stub.h $(O)/seat.o test/t.h | $(O)
	$(CC) $(CFLAGS) $(shell $(PKG_CONFIG) --cflags wayland-client wayland-server) -o $@ test/test_seat.c test/seat_stub.c $(O)/seat.o \
	    $(shell $(PKG_CONFIG) --libs wayland-client wayland-server)

$(O)/test_winsize: test/test_winsize.c src/winsize.h test/t.h | $(O)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(O)/test_scale: test/test_scale.c $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/render: test/render.c test/outside.h $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

$(O)/test_damage: test/test_damage.c $(O)/sample.o $(O)/synth.o $(SCREEN_OBJ) $(CORE_OBJ) test/t.h | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(O)/synth.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

# the planner's own handlers (wl.c, no compositor) under random taps, holds, drags, syncs, turns and scale changes: for a
# sanitizer build (CFLAGS="-O1 -g -fsanitize=address,undefined"); its steps and seed: test_monkey [steps [seed]]
$(O)/test_monkey: test/test_monkey.c src/wl.c $(O)/sample.o $(O)/synth.o $(O)/pim.o $(O)/askbus.o $(O)/seat.o $(PROTO_C) $(PROTO_H) $(SCREEN_OBJ) $(CORE_OBJ) test/t.h $(HW_DEP) | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) $(HW_CFLAGS) -I$(O)/proto $(shell $(PKG_CONFIG) --cflags $(WL_PKGS) $(PIM_PKGS)) -Wno-unused-function -o $@ $< \
	    $(O)/sample.o $(O)/synth.o $(O)/pim.o $(O)/askbus.o $(O)/seat.o $(PROTO_C) $(SCREEN_OBJ) $(CORE_OBJ) \
	    $(SCREEN_LIBS) $(HW_LIBS) $(shell $(PKG_CONFIG) --libs $(WL_PKGS)) $(PIM_LIBS) $(LDLIBS) $(UI_RPATH)

check: $(O)/test_monkey $(O)/test_damage $(O)/test_ask $(O)/test_askbus $(O)/test_store $(O)/test_journal $(O)/test_tz $(O)/test_rrule $(O)/test_repeat $(O)/test_calendars $(O)/test_settle $(O)/test_lanes $(O)/test_content $(O)/test_view $(O)/test_jview $(O)/test_popup $(O)/test_editor $(O)/test_frame $(O)/test_regions $(O)/test_scale $(O)/test_winsize $(O)/test_seat $(O)/test_speed $(O)/test_outside $(O)/test_pimq $(O)/test_keep $(O)/test_i18n $(O)/render all
	python3 tools/i18n check
	./$(O)/test_i18n
	./$(O)/test_store
	./$(O)/test_journal
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_ask
	DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/bus ./$(O)/test_askbus absent
	./$(O)/test_tz
	./$(O)/test_rrule
	./$(O)/test_repeat
	./$(O)/test_calendars
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_pimq
	./$(O)/test_keep
	./$(O)/test_settle
	./$(O)/test_lanes
	./$(O)/test_content
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_frame
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_regions
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_view
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_jview
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_popup
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_editor
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_scale
	./$(O)/test_winsize
	./$(O)/test_seat
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_speed
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_damage
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_outside
	for seed in 1 2 3; do FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_monkey 400 $$seed || exit 1; done
	sh test/exitlog.sh $(O)/glassine-planner
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/render
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/render 1.6
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/render 2 150
	$(MAKE) check-home
	$(MAKE) check-german

# bench: what a view change costs (test/bench.c); not part of check
$(O)/synth.o: test/synth.c test/synth.h src/store.h | $(O)
	$(CC) $(CFLAGS) -c -o $@ $<

$(O)/bench: test/bench.c $(O)/sample.o $(O)/synth.o $(SCREEN_OBJ) $(CORE_OBJ) | $(O)
	$(CC) $(CFLAGS) $(SCREEN_CFLAGS) -o $@ $< $(O)/sample.o $(O)/synth.o $(SCREEN_OBJ) $(CORE_OBJ) $(SCREEN_LIBS) $(LDLIBS) $(UI_RPATH)

renders: $(O)/render
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/render

# The same in German (po/de.po), in out/de: what is stored reads the same (the tests of it compare
# the English words), and the screens are rendered into out/de/out/renders*.
GERMAN = LANG=de_DE.UTF-8 GLASSINE_LOCALE_FILE=/nonexistent GLASSINE_LOCALEDIR=$(CURDIR)/$(O)/de/locale
check-german: $(O)/test_store $(O)/test_journal $(O)/test_editor $(O)/render $(O)/test_home
	python3 tools/i18n compile $(O)/de/locale
	$(GERMAN) ./$(O)/test_store
	$(GERMAN) ./$(O)/test_journal
	FONTCONFIG_FILE=$$(sh test/fonts.sh) $(GERMAN) ./$(O)/test_editor
	export FONTCONFIG_FILE=$$(sh test/fonts.sh) $(GERMAN) && cd $(O)/de && ../render && ../render 1.6 && ../render 2 150 && ../test_home

install: all
	python3 tools/i18n compile $(DESTDIR)$(PREFIX)/share/locale
	install -Dm755 $(O)/glassine-planner $(DESTDIR)$(PREFIX)/bin/glassine-planner
	install -Dm644 data/org.glassine.Planner.desktop $(DESTDIR)$(PREFIX)/share/applications/org.glassine.Planner.desktop
	sed 's|/usr/bin/glassine-planner|$(PREFIX)/bin/glassine-planner|g' data/org.glassine.Planner.service | install -Dm644 /dev/stdin $(DESTDIR)$(PREFIX)/share/dbus-1/services/org.glassine.Planner.service
	for f in PatrickHand-Regular.ttf PatrickHand-OFL.txt Itim-Regular.ttf Itim-OFL.txt NOTICE.md; do \
		install -Dm644 data/fonts/$$f $(DESTDIR)$(PREFIX)/share/fonts/glassine-planner/$$f || exit 1; done

clean:
	rm -rf $(O)

.PHONY: all check check-german check-pim check-search check-speed renders install clean

# ---- the planner's widgets for Home (spec 004): modules/<id>/widget.toml + module.so, one source built four times ----
# glassine-home/module.h (Home's module interface, glassine-home-dev): test/home.sh finds it ($GLASSINE_HOME_INC,
# installed, ../home, else a clone of GlassineOS/home in out/home-src). The planner's objects are built again for the
# modules (PIC).
#   make home-modules   the four modules in out/modules (a tree as Home's module folder: module/<id>/)
#   make check-home     the widgets' data, drawing, taps and wakes (also part of check)
HOME_INC = $(shell sh test/home.sh)
HW_IDS := planner-today planner-week planner-todos planner-month
HW_KINDS := planner-today:HW_TODAY planner-week:HW_WEEK planner-todos:HW_TODO planner-month:HW_MONTH
PICFLAGS := -fPIC -fvisibility=hidden
PIC_BASE := $(BASE:%=$(O)/pic/%.o)
PIC_FLEX := $(FLEX_OBJ:$(O)/%.o=$(O)/pic/%.o)
PIC_SCREEN := $(SCREEN:%=$(O)/pic/%.o)
PIC_OBJ := $(PIC_BASE) $(PIC_FLEX) $(PIC_SCREEN) $(O)/pic/hdata.o $(O)/pic/hdraw.o
GLIB_CFLAGS = $(shell $(PKG_CONFIG) --cflags glib-2.0)
GLIB_LIBS = $(shell $(PKG_CONFIG) --libs glib-2.0)

$(O)/pic:
	mkdir -p $@

$(PIC_BASE): $(O)/pic/%.o: src/%.c src/*.h | $(O)/pic
	$(CC) $(CFLAGS) $(PICFLAGS) -c -o $@ $<

$(PIC_FLEX) $(PIC_SCREEN) $(O)/pic/hdraw.o: $(O)/pic/%.o: src/%.c src/*.h src/jview.inc $(UI_DEP) | $(O)/pic
	$(CC) $(CFLAGS) $(PICFLAGS) $(SCREEN_CFLAGS) -c -o $@ $<

$(O)/pic/hdata.o: src/hdata.c src/*.h | $(O)/pic
	$(CC) $(CFLAGS) $(PICFLAGS) $(GLIB_CFLAGS) -c -o $@ $<

define HWMOD
$(O)/modules/module/$(1)/module.so: src/hmod.c src/hdraw.h src/hdata.h $(PIC_OBJ) modules/$(1)/widget.toml $(UI_DEP) | $(O)/pic
	mkdir -p $(O)/modules/module/$(1)
	cp modules/$(1)/widget.* $(O)/modules/module/$(1)/
	$(CC) $(CFLAGS) $(PICFLAGS) -shared -Wl,-z,defs -DHW_KIND=$(2) -I$(HOME_INC) $(SCREEN_CFLAGS) $(GLIB_CFLAGS) \
	    -o $$@ src/hmod.c $(PIC_OBJ) $(SCREEN_LIBS) $(GLIB_LIBS) $(LDLIBS) $(UI_RPATH)
endef
$(foreach m,$(HW_KINDS),$(eval $(call HWMOD,$(word 1,$(subst :, ,$(m))),$(word 2,$(subst :, ,$(m))))))

HW_SO := $(HW_IDS:%=$(O)/modules/module/%/module.so)
home-modules: $(HW_SO)

# Home's system module folder: owned by root, writable by no one else (home spec 001 FR-061)
install-home: $(HW_SO)
	for i in $(HW_IDS); do \
		install -Dm755 $(O)/modules/module/$$i/module.so $(DESTDIR)$(PREFIX)/lib/glassine-home/modules/module/$$i/module.so || exit 1; \
		for f in modules/$$i/widget.*; do install -Dm644 $$f $(DESTDIR)$(PREFIX)/lib/glassine-home/modules/module/$$i/$$(basename $$f) || exit 1; done; \
	done
install: install-home

# the widgets: data, drawing, taps, wakes (test/test_home.c loads the built modules the way Home does, with a stand-in Home)
$(O)/test_home: test/test_home.c test/t.h $(O)/sample.o $(PIC_OBJ) $(HW_SO) | $(O)
	$(CC) $(CFLAGS) -I$(HOME_INC) $(SCREEN_CFLAGS) $(GLIB_CFLAGS) -DMODDIR='"$(CURDIR)/$(O)/modules"' -o $@ test/test_home.c $(O)/sample.o \
	    $(PIC_OBJ) $(SCREEN_LIBS) $(GLIB_LIBS) -ldl $(LDLIBS) $(UI_RPATH)

check-home: $(O)/test_home
	FONTCONFIG_FILE=$$(sh test/fonts.sh) ./$(O)/test_home

.PHONY: home-modules install-home check-home
