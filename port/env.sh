export T733_HOME="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export PATH="$T733_HOME/.venv/bin:$T733_HOME/local/usr/bin:$PATH"
export LD_LIBRARY_PATH="$T733_HOME/local/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export UNIXNU_BASE="$T733_HOME/core" UNIXNU_TOOLCHAIN="$T733_HOME/toolchain" PYTHON="$T733_HOME/.venv/bin/python3"
