#!/bin/bash
# SPDX-License-Identifier: BSD-3-Clause
#
# Wrapper for libcamera's gen-tp-header.py.
#
# The script computes pathlib.Path(output).absolute().relative_to(argv[1]),
# which requires both the include build dir and the output to be absolute.
# Soong passes sandbox-relative ("./out/...") paths inside sbox, so make them
# absolute before handing over.
#
# Usage: tp_pathfix.sh <lcam_gen_tp_host> <include_build_dir> <output> <template> <tp files...>

set -e

abspath() {
    case "$1" in
        /*) printf '%s' "$1" ;;
        *) printf '%s' "${PWD}/${1#./}" ;;
    esac
}

tool=$1
shift

inc=$(abspath "$1")
out=$(abspath "$2")
shift 2

exec "$tool" "$inc" "$out" "$@"
