# Quake (id Software GPL release) -- SDL2 build for macOS and Linux, kept as a vanilla reference.
#   make              build the engine
#   make data         copy game data from your own Quake install (GAMEDIR) into id1/
#   make run          build (if needed) and start the game
#   make qwcl         build id's QuakeWorld client (Quake/QW/client, software renderer) on SDL2
#   make clean        remove build output
# Pass engine arguments with ARGS, e.g.  make run ARGS="-width 800 -height 600 +map e1m1"
# Game data is copyrighted and is never part of this repository.

ENGINE_DIR = Quake/WinQuake
ENGINE     = $(ENGINE_DIR)/build-$(shell uname -s | tr A-Z a-z)/quake
GAMEDIR   ?= $(HOME)/Games/Quake
ARGS      ?=
QW_DIR     = Quake/QW
QWCL       = $(QW_DIR)/build-$(shell uname -s | tr A-Z a-z)/qwcl

all: $(ENGINE)

$(ENGINE): FORCE
	$(MAKE) -s -C $(ENGINE_DIR) -f Makefile.sdl

qwcl: $(QWCL)

$(QWCL): FORCE
	$(MAKE) -s -C $(QW_DIR) -f Makefile.sdl

id1/default.cfg: config/default.cfg
	@mkdir -p id1
	cp config/default.cfg id1/default.cfg

data: id1/default.cfg
	@mkdir -p id1/music id1/localization
	@set -e; found=0; for p in "$(GAMEDIR)"/id1/pak*.pak; do \
		[ -f "$$p" ] || continue; found=1; echo "copy $$p"; cp -p "$$p" id1/; done; \
	[ $$found = 1 ] || { echo "no paks in $(GAMEDIR)/id1 (set GAMEDIR=...)"; exit 1; }
	@if [ -d "$(GAMEDIR)/id1/music" ]; then cp -Rp "$(GAMEDIR)/id1/music/." id1/music/; echo "copy music"; fi
	@if [ -f "$(GAMEDIR)/QuakeEX.kpf" ]; then \
		unzip -o -j -q "$(GAMEDIR)/QuakeEX.kpf" localization/loc_english.txt -d id1/localization; \
		echo "extract localization/loc_english.txt from QuakeEX.kpf"; fi

run: all id1/default.cfg
	@[ -f id1/pak0.pak ] || { echo "id1/pak0.pak missing: run 'make data' (GAMEDIR=/path/to/Quake)"; exit 1; }
	./run.sh $(ARGS)

clean:
	$(MAKE) -C $(ENGINE_DIR) -f Makefile.sdl clean
	$(MAKE) -C $(QW_DIR) -f Makefile.sdl clean

FORCE:
.PHONY: all qwcl data run clean FORCE
