#!/bin/bash
# PortMaster launch script for pocketfedi.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source $controlfolder/control.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/pocketfedi"
cd "$GAMEDIR"
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
chmod +x "$GAMEDIR/pocketfedi"

# First start: create config.ini from the template (demo mode on, so there
# is something to see before accounts are entered).
if [ ! -f "$GAMEDIR/config.ini" ]; then
  sed 's/^demo = false/demo = true/' "$GAMEDIR/config.example.ini" > "$GAMEDIR/config.ini"
fi

"$GAMEDIR/pocketfedi" --base "$GAMEDIR" --config "$GAMEDIR/config.ini" --fullscreen

pm_finish 2>/dev/null
