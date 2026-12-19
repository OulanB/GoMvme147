#!/bin/sh
# Adds the built-in Em68030 / GoMvme147 framebuffer and input drivers to a Linux
# kernel tree (arch/m68k/mvme147). Usage, from the directory of this script:
#   ./install-em68030-drivers.sh /path/to/linux
set -e
K=${1:?usage: $0 /path/to/linux}
D=$(cd "$(dirname "$0")" && pwd)
M="$K/arch/m68k/mvme147/Makefile"

cp "$D/arch/m68k/mvme147/em68030fb.c" "$D/arch/m68k/mvme147/em68030input.c" "$K/arch/m68k/mvme147/"

if ! grep -q em68030fb "$M"; then
	cat >> "$M" <<'EOF'

# Em68030 / GoMvme147 virtual framebuffer and keyboard / mouse (built in)
obj-y				+= em68030fb.o
ifeq ($(CONFIG_INPUT),y)
obj-y				+= em68030input.o
endif
EOF
fi
echo "done: $M"
tail -6 "$M"
