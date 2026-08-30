// timer_tests — GBA hardware timers (TIMER0..3) via GbaIo.
//
// The timer state machines live in GbaIo (tick_timers / timer_* shadow
// registers), so this suite drives them through the IO-register surface
// exactly like guest code would:
//
//   TIMERxCNT_L  = 0x100 + x*4   (reload value)
//   TIMERxCNT_H  = 0x102 + x*4   (control)
//     bits 1..0  prescaler  (0=1, 1=64, 2=256, 3=1024)
//     bit  2     cascade from previous timer (currently not ticked)
//     bit  6     IRQ on overflow enable
//     bit  7     timer enable
//
// A CNT_H write whose enable bit rises reloads the counter from the
// reload register and clears the prescaler accumulator. Each overflow
// reloads the counter and pends the timer's IRQ bit in IF when bit 6
// is set. Reference: GBATEK § "GBA Timers".

#include <cstdint>
#include <cstdio>

#include "gba_io.h"

namespace {

// Timer register layout.
constexpr uint32_t kCntL0 = 0x100;
constexpr uint32_t kCntH0 = 0x102;
constexpr uint16_t kEnable  = 0x0080;
constexpr uint16_t kIrqEn   = 0x0040;
constexpr uint16_t kCascade = 0x0004;

int failures = 0;

void check_eq(const char* test, const char* tag, uint32_t got,
              uint32_t expected) {
    if (got != expected) {
        std::printf("FAIL %s: %s = 0x%X (expected 0x%X)\n",
                    test, tag, got, expected);
        ++failures;
    }
}

void check_bool(const char* test, const char* tag, bool got, bool expected) {
    if (got != expected) {
        std::printf("FAIL %s: %s = %d (expected %d)\n",
                    test, tag, got ? 1 : 0, expected ? 1 : 0);
        ++failures;
    }
}

uint16_t timer_counter(gba::GbaIo& io, int timer) {
    return io.read16(kCntL0 + static_cast<uint32_t>(timer) * 4u);
}

// Prescaler 1: the counter advances one tick per CPU cycle.
void test_prescaler_1_counts_cycles() {
    const char* T = "prescaler_1";
    gba::GbaIo io;
    io.write16(kCntH0, kEnable);           // enable, prescale 1, no IRQ
    check_eq(T, "counter starts at reload", timer_counter(io, 0), 0);

    io.tick_timers(1);
    check_eq(T, "one cycle -> counter 1", timer_counter(io, 0), 1);
    io.tick_timers(3);
    check_eq(T, "four cycles -> counter 4", timer_counter(io, 0), 4);
}

// Prescaler 64: 63 cycles do nothing, the 64th advances the counter.
void test_prescaler_64() {
    const char* T = "prescaler_64";
    gba::GbaIo io;
    io.write16(kCntH0, kEnable | 0x0001);  // prescale 64

    io.tick_timers(63);
    check_eq(T, "63 cycles -> counter 0", timer_counter(io, 0), 0);
    io.tick_timers(1);
    check_eq(T, "64 cycles -> counter 1", timer_counter(io, 0), 1);

    // Prescaler remainder is carried across tick boundaries.
    io.tick_timers(1);
    check_eq(T, "65 cycles -> counter 1 (remainder held)", timer_counter(io, 0), 1);
    io.tick_timers(63);
    check_eq(T, "128 cycles -> counter 2", timer_counter(io, 0), 2);
}

// Prescaler 256 and 1024 accumulate the same way.
void test_prescaler_256_and_1024() {
    gba::GbaIo io;
    io.write16(kCntH0, kEnable | 0x0002);  // prescale 256
    io.tick_timers(255);
    check_eq("prescaler_256", "255 cycles -> 0", timer_counter(io, 0), 0);
    io.tick_timers(1);
    check_eq("prescaler_256", "256 cycles -> 1", timer_counter(io, 0), 1);

    gba::GbaIo io2;
    io2.write16(kCntH0, kEnable | 0x0003);  // prescale 1024
    io2.tick_timers(1023);
    check_eq("prescaler_1024", "1023 cycles -> 0", timer_counter(io2, 0), 0);
    io2.tick_timers(1);
    check_eq("prescaler_1024", "1024 cycles -> 1", timer_counter(io2, 0), 1);
}

// An overflow reloads the counter from TIMERxCNT_L and pends the timer IRQ
// when the IRQ-enable bit is set.
void test_overflow_reloads_and_pends_irq() {
    const char* T = "overflow_irq";
    gba::GbaIo io;
    io.write16(kCntL0, 0xFFFE);
    io.write16(kCntH0, kEnable | kIrqEn);
    check_eq(T, "counter reloaded to 0xFFFE", timer_counter(io, 0), 0xFFFE);

    io.tick_timers(2);  // exactly one overflow
    check_eq(T, "counter reloaded after overflow", timer_counter(io, 0), 0xFFFE);
    check_eq(T, "timer0 IRQ pended",
             io.if_reg() & gba::GbaIo::IrqTimer0, gba::GbaIo::IrqTimer0);
}

// Without the IRQ-enable bit, the overflow still reloads but does not pend.
void test_irq_requires_irq_enable_bit() {
    const char* T = "irq_gate";
    gba::GbaIo io;
    io.write16(kCntL0, 0xFFFE);
    io.write16(kCntH0, kEnable);           // no IRQ bit
    io.tick_timers(2);
    check_eq(T, "counter still reloads", timer_counter(io, 0), 0xFFFE);
    check_eq(T, "no IRQ pended", io.if_reg() & gba::GbaIo::IrqTimer0, 0);
}

// Each timer pends its own IF bit (Timer0..3 = bits 3..6).
void test_timer1_pends_its_own_irq_bit() {
    const char* T = "timer1_irq";
    gba::GbaIo io;
    io.write16(kCntL0 + 4, 0xFFFE);
    io.write16(kCntH0 + 4, kEnable | kIrqEn);
    io.tick_timers(2);
    check_eq(T, "timer1 IRQ pended",
             io.if_reg() & gba::GbaIo::IrqTimer1, gba::GbaIo::IrqTimer1);
    check_eq(T, "timer0 bit untouched", io.if_reg() & gba::GbaIo::IrqTimer0, 0);
}

// Writing CNT_H with a rising enable edge reloads the counter from CNT_L.
void test_enable_edge_reloads_counter() {
    const char* T = "enable_edge";
    gba::GbaIo io;
    io.write16(kCntL0, 0x1234);            // reload while disabled
    io.write16(kCntH0, 0x0000);            // still disabled: no reload yet
    check_eq(T, "disabled write does not reload", timer_counter(io, 0), 0);

    io.write16(kCntH0, kEnable);           // rising enable edge
    check_eq(T, "enable edge loads reload value", timer_counter(io, 0), 0x1234);
}

// Disabling a timer freezes its counter; re-enabling restarts from reload.
void test_disable_freezes_counter() {
    const char* T = "disable_freezes";
    gba::GbaIo io;
    io.write16(kCntH0, kEnable);
    io.tick_timers(10);
    check_eq(T, "counter advanced to 10", timer_counter(io, 0), 10);

    io.write16(kCntH0, 0x0000);            // disable (no enable bit)
    io.tick_timers(1000);
    check_eq(T, "counter frozen while disabled", timer_counter(io, 0), 10);

    io.write16(kCntH0, kEnable);           // re-enable: reload + restart
    check_eq(T, "re-enable reloads", timer_counter(io, 0), 0);
}

// Writing a new reload while running does not disturb the live counter;
// the new value is used at the next overflow.
void test_reload_write_does_not_touch_running_counter() {
    const char* T = "reload_while_running";
    gba::GbaIo io;
    io.write16(kCntH0, kEnable);
    io.tick_timers(5);
    check_eq(T, "counter at 5", timer_counter(io, 0), 5);

    io.write16(kCntL0, 0x0100);            // new reload
    check_eq(T, "running counter untouched", timer_counter(io, 0), 5);

    io.tick_timers(0xFFFB);                // overflow onto the new reload
    check_eq(T, "overflow uses new reload", timer_counter(io, 0), 0x0100);
}

// Cascade timers are currently not advanced by tick_timers (documented
// limitation: "cascade timers are not needed by BIOS audio"). Lock in the
// observed behavior so a future cascade implementation updates this test.
void test_cascade_timer_is_not_ticked() {
    const char* T = "cascade";
    gba::GbaIo io;
    io.write16(kCntL0, 0);
    io.write16(kCntH0, kEnable | kCascade);  // enable + cascade
    io.tick_timers(100);
    check_eq(T, "cascade timer does not advance", timer_counter(io, 0), 0);
    check_eq(T, "no overflow IRQ", io.if_reg() & gba::GbaIo::IrqTimer0, 0);
}

// cycles_until_next_timer_event reports the min over enabled timers; the
// prescaler is folded in and the already-accumulated cycles subtracted.
void test_cycles_until_next_event() {
    const char* T = "cycles_until";
    gba::GbaIo io;
    check_eq(T, "no timers -> none", io.cycles_until_next_timer_event(),
             0xFFFFFFFFu);

    io.write16(kCntL0, 0xFFFE);
    io.write16(kCntH0, kEnable);           // prescale 1: 2 cycles to overflow
    check_eq(T, "2 cycles away", io.cycles_until_next_timer_event(), 2);

    // A prescaler-64 timer with the same counter is 128 cycles away; the
    // min must still be 2.
    io.write16(kCntL0 + 4, 0xFFFE);
    io.write16(kCntH0 + 4, kEnable | 0x0001);
    check_eq(T, "min over two timers", io.cycles_until_next_timer_event(), 2);

    // After partially advancing, the remaining time shrinks.
    io.tick_timers(1);
    check_eq(T, "1 cycle closer", io.cycles_until_next_timer_event(), 1);
}

// A timer can overflow multiple times in one tick; the IRQ refires on every
// overflow, not just the first.
void test_multiple_overflows_and_refire() {
    const char* T = "multiple_overflow";
    gba::GbaIo io;
    io.write16(kCntL0, 0xFFFF);            // overflows every 1 cycle
    io.write16(kCntH0, kEnable | kIrqEn);
    io.tick_timers(2);
    check_eq(T, "counter back to 0xFFFF", timer_counter(io, 0), 0xFFFF);
    check_eq(T, "IF set after burst", io.if_reg() & gba::GbaIo::IrqTimer0,
             gba::GbaIo::IrqTimer0);

    // Acknowledge and tick again: the timer must re-pend.
    io.write16(gba::IoReg::IF, gba::GbaIo::IrqTimer0);
    check_eq(T, "IF cleared by write-1", io.if_reg() & gba::GbaIo::IrqTimer0, 0);
    io.tick_timers(1);
    check_eq(T, "IRQ refired on next overflow",
             io.if_reg() & gba::GbaIo::IrqTimer0, gba::GbaIo::IrqTimer0);
}

// The counter is observable through the IO page at any time (read16 of the
// CNT_L address returns the live counter, not the stored reload). Enabling
// loads the counter from the reload register, so a 7-cycle tick from reload
// 0xABCD reads 0xABD4 — the live value, not the reload.
void test_counter_reads_live_value() {
    const char* T = "live_read";
    gba::GbaIo io;
    io.write16(kCntL0, 0xABCD);
    io.write16(kCntH0, kEnable);
    io.tick_timers(7);
    check_eq(T, "read16(CNT_L) returns live counter",
             io.read16(kCntL0), 0xABD4);

    // The control register at CNT_L+2 is the control word, not the reload.
    check_eq(T, "CNT_H holds control, not reload",
             io.read16(kCntL0 + 2), kEnable);
}

}  // namespace

int main() {
    test_prescaler_1_counts_cycles();
    test_prescaler_64();
    test_prescaler_256_and_1024();
    test_overflow_reloads_and_pends_irq();
    test_irq_requires_irq_enable_bit();
    test_timer1_pends_its_own_irq_bit();
    test_enable_edge_reloads_counter();
    test_disable_freezes_counter();
    test_reload_write_does_not_touch_running_counter();
    test_cascade_timer_is_not_ticked();
    test_cycles_until_next_event();
    test_multiple_overflows_and_refire();
    test_counter_reads_live_value();

    if (failures) {
        std::printf("timer_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("timer_tests: all checks passed\n");
    return 0;
}
