// 2114 static RAM tester (Motorola MCM2114P20 and other 2114s: 1024 x 4 bit, 18-pin DIP,
// single 5 V supply, common I/O, no /OE pin)
//
// Board: Arduino Uno or Nano (ATmega328P). D0/D1 stay free for Serial.
// Nothing runs at reset: open the serial monitor (115200 baud, line ending Newline)
// and send one command per line:
//   t = run the full suite once, l = loop the suite until you send any line,
//   h = help
//
// Tests (each reports PASS/FAIL; the last line is CHIP GOOD or CHIP BAD):
//   1. data bus     walking 1s and 0s at address 000: stuck and shorted I/O lines
//   2. address bus  power-of-two addresses: stuck, open or shorted A0-A9, aliasing
//   3. solid fill   whole chip 0, then F
//   4. checkerboard 5/A alternating by address, then the inverse
//   5. March MSS    18 operations per cell (every cell read twice and written
//                   twice, which also catches cells that a read or a rewrite
//                   corrupts); run with data backgrounds 0 (the classic test),
//                   plus 5 and 3, which also catch coupling between bits of
//                   the same nibble
//   6. retention    whole chip 0, wait 2 s, read back; then the same with F:
//                   cells that lose their data after a while
// Each test prints at most MAX_PRINTED_ERRORS mismatches, then "+N more".
//
// Pinout checked against Intel's M2114A datasheet. The MCM2114 is described as having the
// industry-standard pinout (from a search excerpt; Motorola's own sheet not read):
//
//            +---\/---+
//    A6   1 -|        |- 18  VCC
//    A5   2 -|        |- 17  A7
//    A4   3 -|        |- 16  A8
//    A3   4 -|  2114  |- 15  A9
//    A0   5 -|        |- 14  I/O1
//    A1   6 -|        |- 13  I/O2
//    A2   7 -|        |- 12  I/O3
//   /CS   8 -|        |- 11  I/O4
//   GND   9 -|        |- 10  /WE
//            +--------+
//
// Wiring. The Arduino's own A0-A5 pins and the chip's A0-A9 lines share names, so
// both are always written out in full:
//
//   Arduino pin   2114 signal   2114 pin
//   -----------   -----------   --------
//   D4            A0            5
//   D5            A1            6
//   D6            A2            7
//   D7            A3            4
//   D8            A4            3
//   D9            A5            2
//   D10           A6            1
//   D11           A7            17
//   D12           A8            16
//   D13           A9            15
//   Arduino A0    I/O1          14
//   Arduino A1    I/O2          13
//   Arduino A2    I/O3          12
//   Arduino A3    I/O4          11
//   Arduino A4    /CS           8
//   Arduino A5    /WE           10
//   5V            VCC           18
//   GND           GND           9
//   D2            green LED (CHIP GOOD) + 1k resistor to GND   (optional)
//   D3            red LED (CHIP BAD) + 1k resistor to GND      (optional)
//
// LEDs: both light for 0.5 s at power-up (lamp test). While a run is going the green
// one blinks; afterwards green stays on for CHIP GOOD, red for CHIP BAD. In loop mode
// red comes on as soon as one pass fails and stays on. Runs are still started from
// the serial monitor. The sketch works the same without the LEDs.
//
// Hardware notes:
// - 10k pull-ups from /CS (pin 8) and /WE (pin 10) to 5V: every Arduino pin floats while
//   the bootloader runs, and a floating /WE with /CS low can write garbage.
// - 100 nF ceramic capacitor across VCC/GND right at the chip. An NMOS 2114 draws up to
//   ~70-100 mA; USB power is enough.
// - Logic levels: the 2114 guarantees only 2.4 V for a high output, while the
//   ATmega328P wants 3.0 V; real chips with this light load sit well above that and
//   the pull-ups help. If a known-good chip shows sporadic "read low", suspect levels
//   (or a weak VCC) before the chip.
// - D13 carries an address line on purpose: the bootloader blinks it, and on the Nano
//   its LED loads it, so it must not be /CS, /WE or a data line.
// - Insert and remove the chip with the power off, and check pin 1 (notch / dot end)
//   before powering up: a 2114 plugged in backwards gets 5V on its GND pin.
// - Same wiring as a table, plus usage: README.md next to this file.
//
// Bus handling (the 2114 drives I/O whenever /CS is low and /WE is high):
// - Idle: /CS high, /WE high, address pins driven, data pins INPUT_PULLUP.
// - Write: address set while /WE is high (datasheet: /WE must be high during address
//   changes), then /WE low with /CS still high, data pins to OUTPUT, /CS pulsed low
//   (the write happens during the /CS low pulse), /CS high, data pins back to input,
//   /WE high. The Arduino and the chip never drive the data lines at the same time.
// - Read: data pins are already inputs before /CS goes low.
// - Data pins idle as INPUT_PULLUP rather than plain INPUT: an I/O line that nothing
//   drives (empty socket, bent pin, dead output) then reads 1 and is reported as
//   stuck high, instead of reading back the level the Arduino last left on the wire
//   and passing. The pull-up (~35k) is far weaker than the chip's output.
// - Timing: digitalWrite() takes microseconds, far longer than the 200 ns cycle, so
//   the only explicit delay is 1 us with /CS low. A full suite should take roughly
//   10-15 s (estimate, not measured): most of it March MSS, plus the 2 x 2 s
//   retention pauses.
//
// Not tested on hardware yet. Test logic lives in ram_tests.h; host unit tests with a
// fault-injecting fake chip are in tests/test_ram_tests.cpp.

#include "ram_tests.h"

// ------------------------------------------------------------------ pin map
// Rewire here. Index k of ADDRESS_PINS drives the chip's A_k, index b of DATA_PINS
// is I/O(b+1). The *_CHIP_PINS tables are only used to print hints.

const uint8_t ADDRESS_PINS[ADDRESS_LINES] = {4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
const uint8_t ADDRESS_CHIP_PINS[ADDRESS_LINES] = {5, 6, 7, 4, 3, 2, 1, 17, 16, 15};

const uint8_t DATA_PINS[DATA_LINES] = {A0, A1, A2, A3};
const uint8_t DATA_CHIP_PINS[DATA_LINES] = {14, 13, 12, 11};

const uint8_t CS_PIN = A4;  // chip pin 8, active low
const uint8_t WE_PIN = A5;  // chip pin 10, active low

const uint8_t LED_GOOD_PIN = 2;  // green, active high
const uint8_t LED_BAD_PIN = 3;   // red, active high

const uint16_t MAX_PRINTED_ERRORS = 8;  // per test; the count is always complete

// ------------------------------------------------------------------ LEDs

const uint16_t LAMP_TEST_MS = 500;
const uint16_t BLINK_EVERY_OPS = 1024;  // bus operations per green toggle while running
const uint16_t BLINK_PAUSE_MS = 125;    // green toggle period during a retention pause

bool activity_blink = false;
uint16_t operations_since_blink = 0;

void toggle_good_led() {
	digitalWrite(LED_GOOD_PIN, digitalRead(LED_GOOD_PIN) == HIGH ? LOW : HIGH);
}

// called on every chip access; blinks green while a run is going
void count_bus_operation() {
	if (!activity_blink) return;
	if (++operations_since_blink >= BLINK_EVERY_OPS) {
		operations_since_blink = 0;
		toggle_good_led();
	}
}

void set_leds(bool good, bool bad) {
	digitalWrite(LED_GOOD_PIN, good ? HIGH : LOW);
	digitalWrite(LED_BAD_PIN, bad ? HIGH : LOW);
}

void start_activity_blink() {
	operations_since_blink = 0;
	activity_blink = true;
}

void stop_activity_blink() {
	activity_blink = false;
}

// ------------------------------------------------------------------ bus access

void set_address(uint16_t address) {
	for (uint8_t k = 0; k < ADDRESS_LINES; k++) {
		digitalWrite(ADDRESS_PINS[k], (address >> k) & 1);
	}
}

void release_data_bus() {
	for (uint8_t b = 0; b < DATA_LINES; b++) {
		pinMode(DATA_PINS[b], INPUT_PULLUP);
	}
}

struct ArduinoRam : RamIO {
	uint8_t read(uint16_t address) override {
		set_address(address);  // /CS and /WE are high, data pins are inputs
		digitalWrite(CS_PIN, LOW);
		delayMicroseconds(1);  // access time is 200 ns
		uint8_t nibble = 0;
		for (uint8_t b = 0; b < DATA_LINES; b++) {
			if (digitalRead(DATA_PINS[b]) == HIGH) nibble |= (uint8_t)(1 << b);
		}
		digitalWrite(CS_PIN, HIGH);
		count_bus_operation();
		return nibble;
	}

	void write(uint16_t address, uint8_t nibble) override {
		set_address(address);       // /WE still high while the address changes
		digitalWrite(WE_PIN, LOW);  // /CS high: chip deselected, its outputs are off
		for (uint8_t b = 0; b < DATA_LINES; b++) {
			// level first (while still an input), then drive it: no glitch on the line
			digitalWrite(DATA_PINS[b], (nibble >> b) & 1);
			pinMode(DATA_PINS[b], OUTPUT);
		}
		digitalWrite(CS_PIN, LOW);  // write happens while /CS and /WE are both low
		delayMicroseconds(1);       // write time is 120 ns
		digitalWrite(CS_PIN, HIGH);
		release_data_bus();         // data hold time is 0 ns
		digitalWrite(WE_PIN, HIGH);
		count_bus_operation();
	}

	// idle state meanwhile: /CS and /WE high, the chip just holds its data
	void pause_ms(uint16_t ms) override {
		while (ms > 0) {
			const uint16_t step = ms < BLINK_PAUSE_MS ? ms : BLINK_PAUSE_MS;
			delay(step);
			ms -= step;
			if (activity_blink) toggle_good_led();
		}
	}
};

ArduinoRam chip;
LineReader serial_reader;

// ------------------------------------------------------------------ printing

void print_hex(uint16_t value, uint8_t digits) {
	while (digits-- > 0) {
		Serial.print((value >> (4 * digits)) & 0xF, HEX);
	}
}

// "D7" or "A2" (Arduino's analog pins as named on the board)
void print_arduino_pin(uint8_t pin) {
	if (pin >= A0) {
		Serial.print('A');
		Serial.print(pin - A0);
	} else {
		Serial.print('D');
		Serial.print(pin);
	}
}

// "A7 (chip pin 17, Arduino D11)"
void print_address_line(uint8_t line) {
	Serial.print('A');
	Serial.print(line);
	Serial.print(F(" (chip pin "));
	Serial.print(ADDRESS_CHIP_PINS[line]);
	Serial.print(F(", Arduino "));
	print_arduino_pin(ADDRESS_PINS[line]);
	Serial.print(')');
}

// "I/O3 (chip pin 12, Arduino A2)"
void print_data_line(uint8_t bit_index) {
	Serial.print(F("I/O"));
	Serial.print(bit_index + 1);
	Serial.print(F(" (chip pin "));
	Serial.print(DATA_CHIP_PINS[bit_index]);
	Serial.print(F(", Arduino "));
	print_arduino_pin(DATA_PINS[bit_index]);
	Serial.print(')');
}

void print_mismatch(const Mismatch& m, uint16_t error_number) {
	if (error_number > MAX_PRINTED_ERRORS) return;

	Serial.print(F("    "));
	print_hex(m.address, 3);
	Serial.print(F(": expected "));
	print_hex(m.expected, 1);
	Serial.print(F(", read "));
	print_hex(m.actual, 1);
	Serial.print(F("  -> "));

	switch (m.kind) {
		case HintKind::DataBits: {
			const uint8_t diff = (m.expected ^ m.actual) & NIBBLE_MASK;
			bool first = true;
			for (uint8_t b = 0; b < DATA_LINES; b++) {
				if (!((diff >> b) & 1)) continue;
				if (!first) Serial.print(F(", "));
				first = false;
				Serial.print(F("I/O"));
				Serial.print(b + 1);
				Serial.print(((m.actual >> b) & 1) ? F(" read high") : F(" read low"));
			}
			break;
		}
		case HintKind::AddressLine:
			Serial.print(F("000 and "));
			print_hex((uint16_t)(1 << m.line_a), 3);
			Serial.print(F(" are the same cell: A"));
			Serial.print(m.line_a);
			Serial.print(F(" stuck, open or shorted (aliasing)"));
			break;
		case HintKind::AddressShort:
			Serial.print(F("writing "));
			print_hex((uint16_t)(1 << m.line_a), 3);
			Serial.print(F(" changed "));
			print_hex((uint16_t)(1 << m.line_b), 3);
			Serial.print(F(": A"));
			Serial.print(m.line_a);
			Serial.print(F(" and A"));
			Serial.print(m.line_b);
			Serial.print(F(" shorted"));
			break;
	}
	Serial.println();
}

void print_test_name(TestId id) {
	switch (id) {
		case TestId::DataBus:      Serial.print(F("data bus (walking 1s/0s at 000)")); break;
		case TestId::AddressBus:   Serial.print(F("address bus (power-of-two addresses)")); break;
		case TestId::Solid:        Serial.print(F("solid fill 0 and F")); break;
		case TestId::Checkerboard: Serial.print(F("checkerboard 5/A and A/5")); break;
		case TestId::March:        Serial.print(F("March MSS (backgrounds 0, 5, 3)")); break;
		case TestId::Retention:    Serial.print(F("retention (0 and F, 2 s pause each)")); break;
	}
}

// Decoded verdict lines after a failed test.
void print_diagnosis(TestId id, const TestResult& r) {
	if (r.errors > MAX_PRINTED_ERRORS) {
		Serial.print(F("    +"));
		Serial.print(r.errors - MAX_PRINTED_ERRORS);
		Serial.println(F(" more not shown"));
	}

	if (r.stuck_high == NIBBLE_MASK) {
		Serial.println(F("    hint: all I/O lines read high - no chip answering? check VCC, GND,"));
		Serial.println(F("          /CS wiring and that the chip is not in backwards"));
	} else {
		for (uint8_t b = 0; b < DATA_LINES; b++) {
			const bool low = (r.stuck_low >> b) & 1;
			const bool high = (r.stuck_high >> b) & 1;
			if (!low && !high) continue;
			Serial.print(F("    hint: "));
			print_data_line(b);
			Serial.println(low ? F(" stuck low (never read 1)") : F(" stuck high (never read 0)"));
		}
	}

	uint8_t shorted_bits = 0;
	for (uint8_t i = 0; i < DATA_LINES; i++) {
		for (uint8_t j = i + 1; j < DATA_LINES; j++) {
			if (!((r.shorted_pairs >> data_pair_index(i, j)) & 1)) continue;
			shorted_bits |= (uint8_t)((1 << i) | (1 << j));
			Serial.print(F("    hint: "));
			print_data_line(i);
			Serial.print(F(" and "));
			print_data_line(j);
			Serial.println(F(" shorted together"));
		}
	}

	const uint8_t cell_bits = r.bad_bits & (uint8_t)~(r.stuck_low | r.stuck_high | shorted_bits);
	if (cell_bits != 0 && id != TestId::DataBus) {
		Serial.print(F("    hint: wrong at some addresses only (cell faults) on"));
		for (uint8_t b = 0; b < DATA_LINES; b++) {
			if ((cell_bits >> b) & 1) {
				Serial.print(F(" I/O"));
				Serial.print(b + 1);
			}
		}
		Serial.println();
	}

	for (uint8_t k = 0; k < ADDRESS_LINES; k++) {
		if (!((r.bad_address_lines >> k) & 1)) continue;
		Serial.print(F("    hint: suspect address line "));
		print_address_line(k);
		Serial.println();
	}
}

// ------------------------------------------------------------------ the suite

bool stop_requested() {
	return Serial.available() > 0;
}

// Throws away the key that stopped the loop (and its line ending), so it does not
// run as a command.
void drain_input() {
	delay(20);
	while (Serial.available() > 0) Serial.read();
	serial_reader.reset();
}

// Runs all the tests in order. With stop_on_key, a key between two tests ends the
// run early: Stopped if every test so far passed, Bad if one already failed (so a
// failure is never thrown away). The test in progress always finishes.
SuiteOutcome run_suite(bool stop_on_key) {
	bool good = true;
	uint8_t usable_bits = NIBBLE_MASK;

	for (uint8_t t = 0; t < TEST_COUNT; t++) {
		// a pass cut short after a failure still counts as BAD
		if (stop_on_key && stop_requested()) return good ? SuiteOutcome::Stopped : SuiteOutcome::Bad;

		const TestId id = (TestId)t;
		Serial.print(t + 1);
		Serial.print(F("/"));
		Serial.print(TEST_COUNT);
		Serial.print(' ');
		print_test_name(id);
		if (id == TestId::AddressBus && usable_bits != NIBBLE_MASK && usable_bits != 0) {
			Serial.print(F(", compared on the I/O lines that passed test 1"));
		}
		Serial.println();

		const TestResult r = run_test(id, chip, print_mismatch, usable_bits);
		if (id == TestId::DataBus) usable_bits = usable_bits_after(r);

		if (r.skipped) {
			good = false;
			Serial.println(F("  SKIPPED: no working I/O line to test with"));
		} else if (r.errors == 0) {
			Serial.println(F("  PASS"));
		} else {
			good = false;
			print_diagnosis(id, r);
			Serial.print(F("  FAIL ("));
			Serial.print(r.errors);
			Serial.println(r.errors == 1 ? F(" error)") : F(" errors)"));
		}
	}
	return good ? SuiteOutcome::Good : SuiteOutcome::Bad;
}

// last line of a run, on serial and on the LEDs (green = GOOD, red = BAD, steady)
void report_verdict(bool good) {
	stop_activity_blink();
	set_leds(good, !good);
	Serial.println(good ? F("CHIP GOOD") : F("CHIP BAD"));
}

void run_once() {
	set_leds(false, false);
	start_activity_blink();
	const SuiteOutcome outcome = run_suite(false);
	report_verdict(outcome == SuiteOutcome::Good);
}

// Repeats the suite until any line arrives; a chip that fails once is BAD.
void run_loop() {
	drain_input();  // the '\n' after an "l\r" must not count as the stop key
	Serial.println(F("looping - send any line to stop"));
	uint16_t passes = 0;
	uint16_t bad_passes = 0;
	set_leds(false, false);
	start_activity_blink();
	while (true) {
		Serial.print(F("--- pass "));
		Serial.println(passes + 1);
		const SuiteOutcome outcome = run_suite(true);
		if (outcome == SuiteOutcome::Stopped) break;
		passes++;
		if (outcome == SuiteOutcome::Bad) {
			bad_passes++;
			digitalWrite(LED_BAD_PIN, HIGH);  // latched: one bad pass makes the chip BAD
		}
		Serial.print(F("pass "));
		Serial.print(passes);
		Serial.print(outcome == SuiteOutcome::Good ? F(": good") : F(": BAD"));
		Serial.print(F(" (bad so far: "));
		Serial.print(bad_passes);
		Serial.println(')');
		if (stop_requested()) break;
	}
	drain_input();

	Serial.print(F("stopped after "));
	Serial.print(passes);
	Serial.print(F(" passes (a failing pass counts even if cut short), "));
	Serial.print(bad_passes);
	Serial.println(F(" bad"));
	if (passes == 0) {
		stop_activity_blink();
		set_leds(false, false);
		Serial.println(F("no complete pass: no verdict"));
	} else {
		report_verdict(bad_passes == 0);
	}
}

void print_help() {
	Serial.println(F("2114 SRAM tester (1024 x 4) - nothing runs until you ask"));
	Serial.println(F("send one command per line (serial monitor: 115200 baud, line ending Newline)"));
	Serial.println(F("  t   run the full test suite once"));
	Serial.println(F("  l   loop the suite until you send any line (catches chips that fail warm);"));
	Serial.println(F("      it stops once the current test finishes, which can take a few seconds"));
	Serial.println(F("  h   this help"));
}

void setup() {
	// level before direction, so /CS and /WE never dip low on the way to OUTPUT
	digitalWrite(CS_PIN, HIGH);
	pinMode(CS_PIN, OUTPUT);
	digitalWrite(WE_PIN, HIGH);
	pinMode(WE_PIN, OUTPUT);

	for (uint8_t k = 0; k < ADDRESS_LINES; k++) {
		pinMode(ADDRESS_PINS[k], OUTPUT);
	}
	release_data_bus();

	// lamp test: both LEDs on briefly, so a dead LED is not mistaken for a verdict
	pinMode(LED_GOOD_PIN, OUTPUT);
	pinMode(LED_BAD_PIN, OUTPUT);
	set_leds(true, true);
	delay(LAMP_TEST_MS);
	set_leds(false, false);

	Serial.begin(115200);
	// no test here: an Uno or Nano resets every time the serial port is opened
	print_help();
}

void loop() {
	if (!Serial.available()) {
		return;
	}

	switch (serial_reader.feed(Serial.read())) {
		case Command::RunSuite:
			run_once();
			break;
		case Command::LoopSuite:
			run_loop();
			break;
		case Command::Help:
			print_help();
			break;
		case Command::None:
			break;
	}
}
