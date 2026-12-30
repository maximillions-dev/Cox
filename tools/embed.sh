#!/bin/sh
# Turn the linked runtime into a byte array and symbol offsets.
set -eu
export LC_ALL=C
image=$1
trap 'rm -f "$image.part"' EXIT
nm -n "$image" | awk '$3 ~ /^(cox_rw_start|cox_rw_end|cx_init|cx_op|cx_fail|os_alloc|os_exit)$/ {
    print "#define RT_"$3" 0x"$1"u"
}'
objcopy -O binary -j .text "$image" "$image.part"
printf 'static const unsigned char rt_text[] = {\n'
od -An -v -tu1 "$image.part" | awk '{
    for (i = 1; i <= NF; ++i) printf "%d,", $i
    print ""
}'
printf '};\n'
