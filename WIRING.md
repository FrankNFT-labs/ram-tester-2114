# 2114 RAM tester: wiring

Board: Arduino Uno or Nano (ATmega328P). Chip: 2114 / MCM2114P20 (1024 x 4 SRAM, 18-pin DIP).
Pinout checked against Intel's M2114A datasheet. The MCM2114 is described as using the industry-standard pinout; that comes from a search excerpt, and Motorola's own sheet was not read.

The Arduino's analog pins (A0–A5) and the chip's address lines (A0–A9) share names, so this table always says **Arduino A…** or **2114 A…**.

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
| 5V          | VCC         | 18       |
| GND         | GND         | 9        |

D0/D1 carry Serial. D2/D3 are unused.

## Chip pinout (top view, notch up)

```
          +---\/---+
  A6   1 -|        |- 18  VCC
  A5   2 -|        |- 17  A7
  A4   3 -|        |- 16  A8
  A3   4 -|  2114  |- 15  A9
  A0   5 -|        |- 14  I/O1
  A1   6 -|        |- 13  I/O2
  A2   7 -|        |- 12  I/O3
 /CS   8 -|        |- 11  I/O4
 GND   9 -|        |- 10  /WE
          +--------+
```

## Extra parts

- **10k pull-up from /CS (pin 8) to 5V and from /WE (pin 10) to 5V.** While the bootloader runs, every Arduino pin floats. A floating /WE with /CS low can write garbage.
- **100 nF ceramic capacitor across VCC/GND, close to the chip.** An NMOS 2114 draws up to about 70–100 mA, which USB power can supply.

## Cautions

- Insert and remove the chip with the power off. Check pin 1 before powering up: a 2114 plugged in backwards gets 5V on its GND pin.
- The 2114 guarantees only 2.4 V for a high output, while the ATmega328P wants 3.0 V. Real chips under this light load sit well above that, and the pull-ups help. If a known-good chip shows sporadic "read low", suspect the levels (or a weak VCC) before the chip.
- D13 carries a 2114 address line on purpose. The bootloader blinks D13, and the Nano's LED loads it, so D13 must not be /CS, /WE or a data line.
- To rewire, edit `ADDRESS_PINS`, `DATA_PINS`, `CS_PIN` and `WE_PIN` at the top of `ram-tester-2114.ino`, then update this table.
