#!/bin/sh
# Doze for this Mac: builds it when the source is newer, and starts it. Double click
cd "$(dirname "$0")" && sh build.sh run
