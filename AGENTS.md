# AGENTS.md

Espruino is a JavaScript interpreter for microcontrollers. Read [CONTRIBUTING.md](CONTRIBUTING.md)
for coding style, and [tests/README.md](tests/README.md) for the test harness.

## Flash and RAM are scarce

Most targets have very little flash and RAM, and many builds are already close to their limits.

* **Avoid code duplication and static variables at all costs.** A static variable costs RAM
  on every device, all the time. Duplicated code costs flash on every build.
* **Changes that add substantially to flash usage are likely to be refused**, even if they
  make something faster or more correct.
* **The best fix is one that simplifies code, removes duplication and actually reduces flash
  usage.** A fix that does the same job by reusing existing code is better than a special case.
* Don't add indirection or abstraction for its own sake.
* Measure the flash size before and after your change, and report it. Build the same board
  from a clean tree each time, and compare the `text` column of `arm-none-eabi-size` on the
  `.elf` in `bin/`. Use the boards your change affects (for example `BANGLEJS2`, or `PIXLJS`
  for code under `SAVE_ON_FLASH`).
* `scripts/check_code_patterns.py` finds code patterns that waste flash (CI runs it with
  `--github`). Run it on the files you change.

## Test hardware-related code on real hardware

Changes to hardware-related code (peripherals, Bluetooth, timers, flash and storage, power,
anything under `targets/` or board-specific `libs/`) must be tested on real hardware, not just
the Linux build. The Linux build can't exercise this code, and it behaves differently in other
ways too (for example memory layout and timing).

## Building

```sh
make clean; BOARD=LINUX RELEASE=1 make          # Linux build -> bin/espruino
make clean; BOARD=NRF52832DK RELEASE=1 make flash   # build and flash a device
```

* Always `make clean` when switching boards. Generated files (for example
  `gen/platform_config.h`) are not rebuilt and give confusing errors otherwise.
* Extra defines can be passed through the environment, for example
  `DEFINES=-DSAVE_ON_FLASH_MATH BOARD=LINUX RELEASE=1 make` to exercise the cut-down maths
  code on Linux.
* The vendor SDKs under `targetlibs/` are partly gitignored and installed by
  `scripts/provision.sh`. A fresh clone or `git worktree` doesn't have them. For boards with a
  bootloader (for example `BANGLEJS2`), a failed bootloader build makes
  `make/common/NRF5X.make` run `make clean` recursively forever. If a build seems to hang,
  check for runaway `make clean` processes.

## Testing

* Run `bin/espruino --test-all` before and after your change, and compare the *list* of
  failing tests, not just the count. Tests named `*_FAIL.js` are known failures.
* Add a regression test as `tests/test_<name>.js` that sets `result` to `true` on a pass.
  Check that it fails without your fix.
* The Linux build occasionally aborts or hangs on a test, regardless of your change. Re-run
  before blaming your code, and compare with a build without your change.
* For JavaScript behaviour, compare with Node.js, but the ECMAScript spec decides. Node has
  quirks too (for example `Uint8Array.fill(7,undefined,4)` fills the whole array in V8).
* On a device, send and test code using the `espruino` NPM module/command-line tool, and if
testing on the REPL start with `reset()` so earlier state doesn't affect the result. If you
have to send code directly to a REPL on the serial port, you can send each statement prefixed
with `\x10` which turns echo off for that line.

## Interpreter pitfalls

* **Never keep a raw pointer to an unlocked JsVar** across anything that can allocate, run JS,
  garbage collect or defragment. `E.defrag()` moves any unlocked var and zeroes its old
  location. Lock what you point to (string iterators lock their current block).
* **Strings come in several layouts**: flat strings (one contiguous block), multi-block strings,
  and native/flash strings. Function code is usually stored as a flat string, but code typed at
  the REPL, `eval` of built-up strings, and allocations in fragmented memory use multi-block
  strings. Test both layouts when you change string, lexer or ArrayBuffer code.
* Native strings can point into flash (for example from `require("Storage").read`), so don't
  assume data you get a pointer to is writable.

## Performance

* Benchmark on a real device. Linux timings can be badly misleading. In one case, a change cost
  1.8% on Linux and 0.2% on an nRF52.
* Benchmark code in the way it will really be stored: a function body is usually a flat string,
  so it may not exercise the same path as the same code typed at the REPL.
* Report both the speed change and the flash size change.
