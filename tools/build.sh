#!/usr/bin/env sh
# Wrapper: ./tools/build.sh [all|native|overlay|package|source|check|test] [--ndk PATH] [--sdk PATH]
exec python3 "$(dirname "$0")/build.py" "$@"
