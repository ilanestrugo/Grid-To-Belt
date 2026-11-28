#!/usr/bin/env bash
# Run one job line "<id><TAB><command>"; log to logs/<id>.log and record the exit code in logs/status.tsv.
line="$1"
id="${line%%$'\t'*}"
cmd="${line#*$'\t'}"
out=$(sed -n 's/.* -r \([^ ]*\).*/\1/p' <<< "$cmd")
if [ -s "$out" ] && [ "$(grep -c . "$out")" -ge 2 ]; then
  exit 0   # finished in an earlier attempt
fi
rm -f "$out"
start=$(date +%s)
eval "$cmd" > "logs/$id.log" 2>&1
code=$?
printf '%s\t%s\t%s\t%s\n' "$id" "$code" "$(( $(date +%s) - start ))" "$(date -Is)" >> logs/status.tsv
exit 0
