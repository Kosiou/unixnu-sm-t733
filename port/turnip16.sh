#!/bin/bash
set -eo pipefail
source env-v16.sh
core/.cache/mesa-venv/bin/python core/scripts/build-turnip-darwin.py --target ios --abi-directory device/drivers/Adreno6xx
