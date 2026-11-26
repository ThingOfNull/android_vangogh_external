#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
#
# Apply the vangogh platform patches on top of a synced LineageOS tree.
#
# Usage: external/vangogh/apply-patches.sh [android-top]
#
# Every directory under patches/ mirrors a project path in the tree. Patches
# are applied in order with "git am"; a patch whose subject is already in the
# project history is skipped, so the script can be re-run after each "repo sync".

set -euo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
top=${1:-$(cd "$here/../.." && pwd)}

find "$here/patches" -name '*.patch' -printf '%h\n' | sort -u | while read -r dir; do
	project=${dir#"$here/patches/"}
	if [ ! -d "$top/$project" ]; then
		echo "error: $project is not in $top" >&2
		exit 1
	fi
	for patch in "$dir"/*.patch; do
		name=$(basename "$patch")
		subject=$(git mailinfo /dev/null /dev/null <"$patch" | sed -n 's/^Subject: //p')
		history=$(git -C "$top/$project" log --format=%s -n 500)
		if grep -Fxq -- "$subject" <<<"$history"; then
			echo "skip   $project/$name (already applied)"
			continue
		fi
		echo "apply  $project/$name"
		if ! git -C "$top/$project" am --3way --keep-cr "$patch"; then
			git -C "$top/$project" am --abort || true
			echo "error: $project/$name does not apply" >&2
			exit 1
		fi
	done
done
