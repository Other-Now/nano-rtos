# Local WSL toolchain (no sudo): arm-gcc from ~/pico-tools, QEMU 8.2 unpacked
# from Ubuntu debs into ~/rtos-tools/root. CI installs both with apt instead.
#   source tools/env.sh
export PATH="$HOME/pico-tools/arm-gcc/bin:$HOME/rtos-tools/root/usr/bin:$PATH"
export LD_LIBRARY_PATH="$HOME/rtos-tools/root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QEMU_DATA="$HOME/rtos-tools/root/usr/share/qemu"
