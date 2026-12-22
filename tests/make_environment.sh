#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes build/xdg/env.sh at the top of the repository, and the folders it names. The file points the
# folders for settings, data, caches, state and sockets into the build folder and turns the search for
# outside programs off, so that no run of a test or of the program touches the folders of the user.
# docs/developer/testing.md says how it is used. Running the script again writes the same file anew.
#
#   sh tests/make_environment.sh
#   . build/xdg/env.sh

set -eu

top=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
folder=$top/build/xdg

mkdir -p "$folder/config" "$folder/data" "$folder/cache" "$folder/state" "$folder/runtime"
chmod 700 "$folder/runtime"

# The path in single quotes, so that no character of it means anything to the shell that reads it.
quoted=$(printf '%s' "$folder" | sed "s/'/'\\\\''/g")

cat > "$folder/env.sh" <<END
export XDG_CONFIG_HOME='$quoted/config'
export XDG_DATA_HOME='$quoted/data'
export XDG_CACHE_HOME='$quoted/cache'
export XDG_STATE_HOME='$quoted/state'
export XDG_RUNTIME_DIR='$quoted/runtime'
export STARBENCH_EXTERNAL_TOOL_DISCOVERY=0
END

printf 'Wrote %s\n' "$folder/env.sh"
