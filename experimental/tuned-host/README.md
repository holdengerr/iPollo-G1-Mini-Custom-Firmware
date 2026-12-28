# Tuned G22 handoff observer

Experimental component of the native ARM mining host. No installation or service changes. The source is the observer used for [the held-clock measurements](https://github.com/holdengerr/iPollo-G1-Mini-Research/pull/40).

Build with the ARM hard-float GNU/Linux toolchain from this directory.

```sh
arm-none-linux-gnueabihf-gcc -std=c11 -O2 -Wall -Wextra -Werror -static -s service_probe.c -o g1-tuned-probe
```

The native handoff monitor consumes one line per successful sample. Fields in order are the G22 tick counter, remaining status countdown, decoded low sensor code, watchdog countdown and governor countdown. The sensor value has no calibrated Celsius interpretation. A zero code is unusable. The caller must enforce freshness and limits.

The held mode checks the tuned image identifier before and after sampling and requires both compute gates held and both restart timers zero. The active mode omits those held-state requirements and has not been physically qualified. The owned mode checks permissions without opening the bus.

Only use the observer within an exclusive hardware window on the matched application, with the shared I2C lock and independent supervision. It selects register addresses for reads and does not modify register values. Reads are sequential. A failed observation cannot establish inhibition, and a successful one cannot guarantee the state persists. No protection or stop actuator is included.
