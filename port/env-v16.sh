source "$(dirname "${BASH_SOURCE[0]}")/env.sh"
export V16="$T733_HOME/gpu-tools"
export UNIXNU_SDKROOT="$T733_HOME/core/.cache/ios-sdks/iPhoneOS17.5.sdk"
export PATH="$V16/bin:$PATH"
export PYTHONPATH="$T733_HOME/rebuild76${PYTHONPATH:+:$PYTHONPATH}"
export XNU_TOOLCHAIN_BIN="$V16/bin"
export RUSTUP_HOME="$T733_HOME/core/.cache/metal-rustup" CARGO_HOME="$T733_HOME/core/.cache/metal-cargo"
export CARGO_BUILD_JOBS=3
export SDKROOT="$UNIXNU_SDKROOT"
export CC_aarch64_apple_ios="$V16/bin/clang" CXX_aarch64_apple_ios="$V16/bin/clang++" AR_aarch64_apple_ios=/usr/bin/llvm-ar
