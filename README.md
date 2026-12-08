# 2114 RAM tester

An Arduino sketch that tests old 2114 static RAM chips (Motorola MCM2114P20, Intel 2114 and compatibles: 1024 x 4 bit, 18-pin DIP, single 5 V supply) and says which pin looks bad when one fails.

> **Status:** compiles for Uno and Nano, and the test logic passes host unit tests against a simulated faulty chip. **Not yet tested on real hardware.**

- Board: Arduino Uno or Nano (ATmega328P), no extra libraries.
- Chip: 2114 / MCM2114P20 (1024 x 4 SRAM, 18-pin DIP, common I/O, no /OE pin).
- Nothing runs at reset. You start the tests from the serial monitor.

## Wiring

Pinout from Intel's M2114A datasheet. The Motorola MCM2114 uses the same pinout.

The Arduino's analog pins (A0-A5) and the chip's address lines (A0-A9) share names, so this table always says **Arduino A…** or **2114 A…**.

| Arduino pin | 2114 signal | 2114 pin |
|-------------|-------------|----------|
| D4          | 2114 A0     | 5        |
| D5          | 2114 A1     | 6        |
| D6          | 2114 A2     | 7        |
| D7          | 2114 A3     | 4        |
| D8          | 2114 A4     | 3        |
| D9          | 2114 A5     | 2        |
| D10         | 2114 A6     | 1        |
| D11         | 2114 A7     | 17       |
| D12         | 2114 A8     | 16       |
| D13         | 2114 A9     | 15       |
| Arduino A0  | I/O1        | 14       |
| Arduino A1  | I/O2        | 13       |
| Arduino A2  | I/O3        | 12       |
| Arduino A3  | I/O4        | 11       |
| Arduino A4  | /CS         | 8        |
| Arduino A5  | /WE         | 10       |
| 5V via 10k  | /CS pull-up | 8        |
| 5V via 10k  | /WE pull-up | 10       |
| 5V          | VCC         | 18       |
| GND         | GND         | 9        |

Optional pass/fail LEDs (not on the chip):

| Arduino pin | Connects to |
|-------------|-------------|
| D2          | green LED (CHIP GOOD) anode; cathode through 1k to GND |
| D3          | red LED (CHIP BAD) anode; cathode through 1k to GND |

D0/D1 carry Serial.

### Chip pinout (top view, notch up)

```
                       +---\/---+
               A6   1 -|        |- 18  VCC
               A5   2 -|        |- 17  A7
               A4   3 -|        |- 16  A8
               A3   4 -|  2114  |- 15  A9
               A0   5 -|        |- 14  I/O1
               A1   6 -|        |- 13  I/O2
               A2   7 -|        |- 12  I/O3
VCC -| 10K |- /CS   8 -|        |- 11  I/O4
              GND   9 -|        |- 10  /WE -| 10K |- VCC
                       +--------+
```

### Extra parts

- **10k pull-up from /CS (pin 8) to 5V and from /WE (pin 10) to 5V.** While the bootloader runs, every Arduino pin floats. A floating /WE with /CS low can write garbage.
- **100 nF ceramic capacitor across VCC/GND, close to the chip.** An NMOS 2114 draws up to about 70-100 mA, which USB power can supply.
- **Optional: green and red LED, each with a 1k resistor, on D2 and D3.** They show the verdict, so you don't need the serial monitor to see it. The sketch works the same without them.

### Cautions

- Insert and remove the chip with the power off. Check pin 1 before powering up: a 2114 plugged in backwards gets 5V on its GND pin.
- The 2114 guarantees only 2.4 V for a high output, while the ATmega328P wants 3.0 V. Real chips under this light load sit well above that, and the pull-ups help. If a known-good chip shows sporadic "read low", suspect the levels (or a weak VCC) before the chip.
- D13 carries a 2114 address line on purpose. The bootloader blinks D13, and the Nano's LED loads it, so D13 must not be /CS, /WE or a data line.
- To rewire, edit `ADDRESS_PINS`, `DATA_PINS`, `CS_PIN` and `WE_PIN` at the top of `ram-tester-2114.ino`, then update this table.

## Usage

1. Wire the chip as above, with the power off, and plug in the Arduino.
2. Upload the sketch with the Arduino IDE (open `ram-tester-2114.ino`), or with arduino-cli:
   ```bash
   arduino-cli compile --upload --fqbn arduino:avr:uno -p /dev/cu.usbmodemXXXX ram-tester-2114
   ```
   For a Nano use `arduino:avr:nano`, or `arduino:avr:nano:cpu=atmega328old` for clones with the old bootloader.
3. Open the serial monitor at **115200 baud**, line ending **Newline**. The help appears.
4. Send one command per line:

| Command | What it does |
|---------|--------------|
| `t`     | Run the full test suite once. Takes an estimated 10-15 s (not measured yet). |
| `l`     | Loop the suite until you send any line. Run it for a few minutes to catch chips that fail once warm. The chip is BAD if any pass fails. The loop stops once the current test finishes, which can take several seconds (an estimated 6 s during March MSS). |
| `h`     | Show the help. |

A line holding anything else (such as `test`) shows the help, so a typo never starts a test.

### The tests

| # | Test | Catches |
|---|------|---------|
| 1 | Data bus: walking 1s and 0s at address 000 | stuck I/O lines, shorted I/O lines, empty socket |
| 2 | Address bus: power-of-two addresses (000, 001, 002 … 200) | stuck, open or shorted address lines (two addresses landing on one cell) |
| 3 | Solid fill 0, then F | cells that cannot hold a 0 or a 1 |
| 4 | Checkerboard 5/A, then A/5 | neighbouring cells and bits interfering |
| 5 | March MSS with data backgrounds 0, 5 and 3 (every cell read twice and written twice, 18 operations per cell) | the main test: stuck cells, address decoder faults, coupling between cells and between bits of one nibble, and cells that a read or a rewrite of the same value corrupts (which March C- misses) |
| 6 | Retention: fill 0, wait 2 s, read back; then the same with F | cells that lose their data after a while (the other tests read every cell back within a fraction of a second) |

If test 1 finds a bad I/O line, test 2 compares only the I/O lines that passed, so it can still name the right address line.

### Reading the output

Each test prints `PASS` or `FAIL (N errors)`. The last line is **`CHIP GOOD`** or **`CHIP BAD`**.

If the LEDs are fitted:

| LEDs | Meaning |
|------|---------|
| both on for 0.5 s at power-up | lamp test |
| green blinking | a run is going |
| green steady | CHIP GOOD |
| red steady | CHIP BAD |
| red on while green still blinks (loop mode) | at least one pass failed; the chip is BAD whatever the later passes do |
| both off | idle, or a loop stopped before its first pass finished (no verdict) |

On a failure the sketch prints up to 8 mismatches per test, then `+N more not shown`. Each line gives:
- the address,
- the expected and actual values,
- a decoded hint, such as `I/O3 read low`, or `000 and 080 are the same cell: A7 stuck, open or shorted (aliasing)`.

After the mismatches it prints summary hints that name the chip pin and the Arduino pin, for example `I/O3 (chip pin 12, Arduino A2) stuck low (never read 1)` or `suspect address line A7 (chip pin 17, Arduino D11)`.

| Hint | What it means |
|------|---------------|
| All four I/O lines stuck high | Usually no chip is answering. Check VCC, GND, the /CS wiring, and that the chip is not in backwards. |
| A whole I/O line stuck, or an address line flagged | Suspect the wiring or socket first, then the chip. |
| "Wrong at some addresses only (cell faults)" | The chip itself is bad. |

## Host unit tests

The test logic lives in `ram_tests.h`, which has no Arduino code in it. `tests/test_ram_tests.cpp` runs it against a fake 2114 that injects faults: stuck, shorted or undriven I/O lines, stuck and shorted address lines, a bad cell, coupling between cells and between bits, cells that a read or a rewrite corrupts, and a cell that leaks its data. Each test checks that the test logic names the right line. The tests need no framework:

```bash
cd tests
clang++ -std=c++17 -Wall -Wextra -Werror -I.. test_ram_tests.cpp -o test_ram_tests && ./test_ram_tests
```

## Files

| File | Contents |
|------|----------|
| `ram-tester-2114.ino` | pin map, bus timing, serial menu, output |
| `ram_tests.h` | the six tests, fault hints, command parser |
| `tests/test_ram_tests.cpp` | host unit tests with a fault-injecting fake chip |
| `LICENSE` | MIT licence |

## License

MIT, see [LICENSE](LICENSE).
