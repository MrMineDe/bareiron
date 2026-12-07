#!/usr/bin/env bash

# Check for registries before attempting to compile, prevents confusion
if [ ! -f "include/registries.h" ]; then
  echo "Error: 'include/registries.h' is missing."
  echo "Please follow the 'Compilation' section of the README to generate it."
  exit 1
fi

# Default compiler
compiler="cc"

rm -f "bareiron$exe"
$compiler src/*.c -O2 -Iinclude -o"bareiron$exe" -Wl,-Map=firmware.map -g -fstack-usage $windows_linker
# "./bareiron$exe"
