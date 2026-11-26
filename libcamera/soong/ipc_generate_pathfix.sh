#!/bin/bash
# SPDX-License-Identifier: BSD-3-Clause
#
# Wrapper for the libcamera mojom IPC generator (upstream v0.6.0 sources).
#
# Soong genrules run inside sbox with cwd set to the sandbox root, and both the
# pre-parsed .mojom-module input and the --libcamera_output_path are given
# relative to it ("out/..." or "./out/...").
#
# mojom_bindings_generator builds the module path as
#   os.path.join(args.output_dir, RelativePath(filename, args.depth, ...))
# and the libcamera generator writes each output as
#   os.path.join(self.output_dir, filename)
# so:
#   - output_dir must be "." for the output write to land in <cwd>/out/...
#   - the module argument must start with depth; depth "." accepts "./out/..."
#     and resolves the module to <cwd>/out/... as well.
# Normalise the module argument to "./..." and keep both options at ".".
#
# Usage: ipc_generate_pathfix.sh <libcamera_ipc_generate_host> generate ... FILE

set -e

tool=$1
shift

if [ "$1" != "generate" ]; then
    exec "$tool" "$@"
fi
shift

args=()
mod=
for arg in "$@"; do
    case "$arg" in
        *.mojom-module)
            case "$arg" in
                /*)
                    echo "ipc_generate_pathfix.sh: absolute module path unsupported in sbox: $arg" >&2
                    exit 1
                    ;;
                *)
                    arg="./${arg#./}"
                    ;;
            esac
            mod=$arg
            ;;
    esac
    args+=("$arg")
done

if [ -z "$mod" ]; then
    echo "ipc_generate_pathfix.sh: no .mojom-module argument" >&2
    exit 1
fi

# -o is an option of the top-level parser, -d of the "generate" subparser.
exec "$tool" -o . generate -d . "${args[@]}"
