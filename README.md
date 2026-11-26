# Lua

This project is Lua v5.5.1, and Sol2 v3.5.0 packaged for arduino/platformio.

It is tested with the [arduino espressif32](https://github.com/espressif/arduino-esp32)
core on ESP32, ESP32-S3 and ESP32-H2. It also runs on ESP8266, but RAM
is tight there: the tests pass only with Lua's read-only data moved to
flash and a larger loop stack. See [tests/platformio.ini](tests/platformio.ini).

## Usage

To build Sol2, your project must use C++17. You also need to turn off Sol's use of thread-local storage if using a global sol::state.

To remove older C++ standards and build with C++17 in platformio.ini:

```ini
build_flags =
        -std=gnu++17
        -DSOL_NO_THREAD_LOCAL=1

build_unflags =
        -std=gnu++11
        -std=gnu++14
```

## Configuration

Lua is built with 32-bit integers and 32-bit floats (`LUA_32BITS`).

On Arduino, `LUAI_MAXCCALLS` is 16. This limits nested C calls (such as
`pcall`, metamethods, and `table.sort` comparators) and syntax nesting.
Each level takes about 700 bytes of stack on an ESP32-H2, so 16 levels
need about 11K. The default Arduino loop task stack on ESP32 is 8K. To
make it larger, put this in your sketch:

```cpp
SET_LOOP_TASK_STACK_SIZE(16 * 1024);
```

To change the limit, set `-DLUAI_MAXCCALLS=N` in `build_flags`.

On platforms other than ESP32, `io.open`, `io.tmpfile`, `os.remove`,
`os.rename` and `os.tmpname` always fail.

## Examples

See the [examples](examples) directory for some demos.

## Tests

The [tests](tests) directory is a PlatformIO project. It runs checks of
the Lua C API and Sol2, and the upstream Lua test suite.

```sh
cd tests
pio test -e native
pio test -e esp32 --upload-port PORT --test-port PORT
```

[tests/platformio.ini](tests/platformio.ini) lists the boards. On a
device, some files of the Lua test suite fail because they need more
memory or deeper C nesting than the device has.

On an ESP32-S3 that uses its own USB port, do not put the chip in
download mode with the BOOT button. After that, every reset through USB
starts download mode again, and the tests never run. Press the reset
button to recover.

# License

Lua is distributed under the MIT license. See https://www.lua.org/license.html.

Sol2 is distributed under the MIT license. See https://github.com/ThePhD/sol2/blob/develop/LICENSE.txt.

This project is also distributed under the MIT license. See [LICENSE](LICENSE).

