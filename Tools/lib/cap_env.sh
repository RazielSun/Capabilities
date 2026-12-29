# Project and engine resolution for the Capabilities plugin scripts. Sourced, never executed.
#
#   . "$(dirname "${BASH_SOURCE[0]}")/lib/cap_env.sh"
#   cap_resolve_project "$EXPLICIT_PROJECT" || exit $?
#   cap_resolve_engine || exit $?
#
# Defines CAP_PLUGIN_DIR, then CAP_UPROJECT, CAP_PROJECT_ROOT, CAP_UE_ROOT and CAP_EDITOR_CMD. Every failure
# returns 2 and says what to do. No host name and no plugin depth is assumed: the project is the explicit
# --project, else the Git worktree root, else the nearest ancestor, each holding exactly one .uproject.

CAP_PLUGIN_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"

cap_err() { echo "ERROR: $*" >&2; }

# Echo the only .uproject directly inside a directory; nonzero when there are none or several.
_cap_single_uproject() {
	local found=() candidate
	for candidate in "$1"/*.uproject; do
		[ -f "$candidate" ] && found+=("$candidate")
	done
	[ "${#found[@]}" -eq 1 ] || return 1
	printf '%s\n' "${found[0]}"
}

cap_resolve_project() {
	local explicit="${1:-}" uproject="" root
	if [ -n "$explicit" ]; then
		if [ -f "$explicit" ] && [ "${explicit##*.}" = "uproject" ]; then
			uproject="$explicit"
		elif [ -d "$explicit" ]; then
			uproject="$(_cap_single_uproject "$explicit")" \
				|| { cap_err "--project '$explicit' is a directory without exactly one .uproject."; return 2; }
		else
			cap_err "--project '$explicit' is neither a .uproject file nor a directory."
			return 2
		fi
	else
		root="$(git -C "$CAP_PLUGIN_DIR" rev-parse --show-toplevel 2>/dev/null)" || root=""
		[ -n "$root" ] && uproject="$(_cap_single_uproject "$root")" || uproject=""
		root="$CAP_PLUGIN_DIR"
		while [ -z "$uproject" ] && [ "$root" != "/" ]; do
			root="$(dirname "$root")"
			uproject="$(_cap_single_uproject "$root")" || uproject=""
		done
		[ -n "$uproject" ] || { cap_err "no project found above the plugin; pass --project."; return 2; }
	fi
	CAP_UPROJECT="$(cd "$(dirname "$uproject")" && pwd -P)/$(basename "$uproject")"
	CAP_PROJECT_ROOT="$(dirname "$CAP_UPROJECT")"
}

# UE_ROOT wins, else the .uproject's EngineAssociation looked up in Install.ini. Linux only.
cap_resolve_engine() {
	local assoc
	[ "$(uname)" = "Linux" ] || { cap_err "unsupported platform '$(uname)'; the standalone runner is Linux-only."; return 2; }
	assoc="$(sed -n 's/.*"EngineAssociation"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$CAP_UPROJECT")"
	CAP_UE_ROOT="${UE_ROOT:-}"
	if [ -z "$CAP_UE_ROOT" ]; then
		CAP_UE_ROOT="$(sed -n "s|^UE_${assoc}=||p" ~/.config/Epic/UnrealEngine/Install.ini 2>/dev/null | head -1)"
	fi
	CAP_EDITOR_CMD="$CAP_UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd"
	if [ -z "$CAP_UE_ROOT" ] || [ ! -x "$CAP_EDITOR_CMD" ]; then
		cap_err "no engine for association '$assoc'. Set UE_ROOT to an engine root holding Engine/Binaries/Linux/UnrealEditor-Cmd."
		return 2
	fi
	command -v timeout >/dev/null 2>&1 || { cap_err "GNU timeout (coreutils) is required."; return 2; }
}
