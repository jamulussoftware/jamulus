#!/usr/bin/env bash
#
# Copyright (c) 2026
# Author(s): The Jamulus Development Team
# Licensed under AGPL 3.0 or any later version. See COPYING for details.

# Redirect before any command can report an error, including setup failures.
exec > /dev/null 2>&1

set -u
script_dir=$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd) || exit 2
repo=$(CDPATH='' cd -- "$script_dir/../.." && pwd) || exit 2
run_id="step5-calibration-$(date -u +%Y%m%dT%H%M%SZ)-$$" || exit 2
duration=4

while (($#)); do
    case $1 in
        --run-id)
            (($# >= 2)) || exit 2
            run_id=$2
            shift 2
            ;;
        --duration)
            (($# >= 2)) || exit 2
            duration=$2
            shift 2
            ;;
        *) exit 2 ;;
    esac
done
[[ $run_id =~ ^[A-Za-z0-9_-]+$ && $duration =~ ^[0-9]+([.][0-9]+)?$ ]] || exit 2
[[ $duration =~ [1-9] ]] || exit 2

runs="$repo/build/packet-loss-timing/runs"
mkdir -p -- "$runs" || exit 2
mkdir -- "$runs/$run_id" || exit 2
directory="$runs/$run_id"
exec > "$directory/runner.log" 2>&1 || exit 2

printf 'run_id=%s\nrepo=%s\nstarted=%s\n' "$run_id" "$repo" "$(date -u +%FT%TZ)" > "$directory/runner.txt"
printf 'command=python3 test/packet-loss-timing/calibration.py --run-id %s --instrumented-build-id step5-final-20261227 --dummy-pipewire --duration %s --loss --continue-on-cadence-mismatch\n' "$run_id" "$duration" >> "$directory/runner.txt"

cd -- "$repo" || exit 2
export JAMULUS_PACKET_LOSS_WRAPPER=1
python3 test/packet-loss-timing/calibration.py \
    --run-id "$run_id" --instrumented-build-id step5-final-20261227 \
    --dummy-pipewire --duration "$duration" --loss --continue-on-cadence-mismatch
result=$?

printf 'exit_code=%s\nfinished=%s\n' "$result" "$(date -u +%FT%TZ)" > "$directory/exit.txt.tmp"
mv -f -- "$directory/exit.txt.tmp" "$directory/exit.txt" || exit 2
exit "$result"
