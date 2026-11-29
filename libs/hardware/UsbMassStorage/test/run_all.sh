#!/bin/sh
set -eu
cd "$(dirname "$0")"
sh host/run.sh
sh picoink/run.sh
