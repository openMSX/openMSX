#!/bin/sh
# Start as root, then drop to the user that owns the mounted host directory.
#
# This makes the container work for any host user without passing UID/GID
# around (shells do not export UID, and GID is not even defined in bash).
# The reference directory is /src for the dev image and the mounted
# ~/.openMSX for the runtime image (OPENMSX_REF, set in the Dockerfile).
#
# docker-compose.yml starts the containers as root (user: root). The runtime
# image itself defaults to uid 1000; when started as non-root (plain
# "docker run", or --user) the command is simply executed as that user.
#
# Overrides: OPENMSX_UID / OPENMSX_GID. If the owner is root (for example
# rootless Podman, where root maps to the host user), nothing is dropped.
set -e

if [ "$(id -u)" != 0 ]; then
	exec "$@"      # already started as a non-root user (docker run --user ...)
fi

ref="${OPENMSX_REF:-/src}"
uid="${OPENMSX_UID:-$(stat -c %u "$ref" 2>/dev/null || echo 0)}"
gid="${OPENMSX_GID:-$(stat -c %g "$ref" 2>/dev/null || echo 0)}"
if [ "$uid" = 0 ]; then
	exec "$@"
fi

# The home directory (and the ccache directory of the dev image) are created
# root-owned in the image; hand them to the target user. Not recursive, so
# bind mounts and an existing cache are left alone.
for dir in "$HOME" /ccache; do
	[ -d "$dir" ] && chown "$uid:$gid" "$dir"
done

# Supplementary groups: the owners of the GPU and sound device nodes, so that
# /dev/dri and /dev/snd stay accessible whatever the host's group numbers are.
groups="$gid"
for dev in /dev/dri/* /dev/snd/*; do
	[ -e "$dev" ] || continue
	g="$(stat -c %g "$dev")"
	[ "$g" = 0 ] && continue
	case ",$groups," in *",$g,"*) ;; *) groups="$groups,$g" ;; esac
done

exec setpriv --reuid="$uid" --regid="$gid" --groups="$groups" -- "$@"
