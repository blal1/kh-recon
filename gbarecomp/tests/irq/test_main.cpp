// irq_tests — GBA interrupt controller (IE/IF/IME) via GbaIo.
//
// The interrupt machinery lives in GbaIo: devices raise events with
// request_irq(bit) (OR into IF), the CPU entry path consults
// irq_pending() — (IE & IF) != 0 AND IME bit 0 — and the handler
// acknowledges by writing 1s to IF (write-1-to-clear), which the BIOS
// does byte-wise via `STRB R1, [R3, #0x202]`.
//
// Register map (relative to 0x04000000, GBATEK § "GBA Interrupt
// Control"):
//   IE   0x200  u16  interrupt enable mask
//   IF   0x202  u16  interrupt flags (write-1-to-clear)
//   IME  0x208  u16  master enable (bit 0 only)
// Bit positions: VBlank=0, HBlank=1, VCount=2, Timer0..3=3..6,
// Serial=7, DMA0..3=8..11, Keypad=12, Cartridge=13.

#include <cstdint>
#include <cstdio>

#include "gba_io.h"

namespace {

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

void check_true(const char* test, const char* tag, bool cond) {
    check_bool(test, tag, cond, true);
}

void check_false(const char* test, const char* tag, bool cond) {
    check_bool(test, tag, cond, false);
}

// A fresh IO unit has no pending IRQs and no enables.
void test_fresh_state() {
    const char* T = "fresh";
    gba::GbaIo io;
    check_eq(T, "IF starts clear", io.if_reg(), 0);
    check_eq(T, "IE starts clear", io.ie(), 0);
    check_false(T, "IME starts clear", io.ime());
    check_false(T, "no IRQ pending", io.irq_pending());
}

// request_irq sets the corresponding bit in IF and nothing else.
void test_request_irq_sets_if_bit() {
    const char* T = "request";
    gba::GbaIo io;
    io.request_irq(gba::GbaIo::IrqTimer0);
    check_eq(T, "Timer0 bit set in IF", io.if_reg(), gba::GbaIo::IrqTimer0);

    io.request_irq(gba::GbaIo::IrqDma2);
    check_eq(T, "DMA2 bit added", io.if_reg(),
             gba::GbaIo::IrqTimer0 | gba::GbaIo::IrqDma2);
}

// irq_pending needs the bit enabled in IE.
void test_pending_requires_ie() {
    const char* T = "requires_ie";
    gba::GbaIo io;
    io.request_irq(gba::GbaIo::IrqTimer0);
    check_false(T, "IF bit alone does not pend", io.irq_pending());

    io.write16(gba::IoReg::IME, 0x0001);
    check_false(T, "IME alone does not pend", io.irq_pending());

    io.write16(gba::IoReg::IE, gba::GbaIo::IrqTimer0);
    check_true(T, "IE+IF+IME pends", io.irq_pending());
}

// Only the intersection of IE and IF signals; a pending bit that is not
// enabled stays latent.
void test_pending_is_masked_intersection() {
    const char* T = "masked";
    gba::GbaIo io;
    io.write16(gba::IoReg::IME, 0x0001);
    io.write16(gba::IoReg::IE, gba::GbaIo::IrqTimer1);
    io.request_irq(gba::GbaIo::IrqTimer0);
    io.request_irq(gba::GbaIo::IrqTimer1);
    check_true(T, "enabled bit pends", io.irq_pending());

    // Acknowledge Timer1; Timer0 remains latent (not enabled, still in IF).
    io.write16(gba::IoReg::IF, gba::GbaIo::IrqTimer1);
    check_false(T, "latent bit does not pend", io.irq_pending());
    check_eq(T, "latent bit still latched in IF", io.if_reg(),
             gba::GbaIo::IrqTimer0);
}

// IME is the master gate: with IME clear, no IE/IF combination signals.
void test_pending_requires_ime() {
    const char* T = "requires_ime";
    gba::GbaIo io;
    io.write16(gba::IoReg::IE, gba::GbaIo::IrqVBlank);
    io.request_irq(gba::GbaIo::IrqVBlank);
    check_false(T, "no IME -> not pending", io.irq_pending());

    io.write16(gba::IoReg::IME, 0x0001);
    check_true(T, "IME set -> pending", io.irq_pending());

    io.write16(gba::IoReg::IME, 0x0000);
    check_false(T, "IME cleared -> not pending", io.irq_pending());
}

// 16-bit write-1-to-clear acknowledges only the written bits.
void test_if_write1_clears_selected_bits() {
    const char* T = "write1_clear_16";
    gba::GbaIo io;
    io.request_irq(gba::GbaIo::IrqTimer0 | gba::GbaIo::IrqTimer1 |
                   gba::GbaIo::IrqDma0);
    io.write16(gba::IoReg::IF, gba::GbaIo::IrqTimer1);
    check_eq(T, "only Timer1 cleared", io.if_reg(),
             gba::GbaIo::IrqTimer0 | gba::GbaIo::IrqDma0);
}

// Byte-wise write-1-to-clear (BIOS STRB pattern) clears within that byte
// only, leaving the other byte intact.
void test_if_byte_write_clears_within_byte() {
    const char* T = "write1_clear_byte";
    gba::GbaIo io;
    // Timer0..3 + Serial = bits 3..7 (low byte of IF, offset 0x202);
    // DMA0..3 = bits 8..11 (high byte, offset 0x203).
    io.request_irq(gba::GbaIo::IrqTimer0 | gba::GbaIo::IrqDma0);
    io.write8(gba::IoReg::IF, 0x08);            // acknowledge Timer0 byte-wise
    check_eq(T, "Timer0 cleared by STRB", io.if_reg(), gba::GbaIo::IrqDma0);

    io.write8(gba::IoReg::IF + 1, 0x01);        // acknowledge DMA0 (bit 8)
    check_eq(T, "DMA0 cleared by STRB high", io.if_reg(), 0);
}

// request_irq is idempotent: raising an already-set bit is a no-op.
void test_request_irq_is_idempotent() {
    const char* T = "idempotent";
    gba::GbaIo io;
    io.request_irq(gba::GbaIo::IrqTimer2);
    io.request_irq(gba::GbaIo::IrqTimer2);
    check_eq(T, "IF holds a single copy of the bit", io.if_reg(),
             gba::GbaIo::IrqTimer2);
}

// Every IRQ source bit maps to a distinct IF bit and can gate a pending
// state through the full IE/IME path.
void test_all_irq_sources() {
    const char* T = "all_sources";
    const uint16_t sources[] = {
        gba::GbaIo::IrqVBlank, gba::GbaIo::IrqHBlank, gba::GbaIo::IrqVCount,
        gba::GbaIo::IrqTimer0, gba::GbaIo::IrqTimer1, gba::GbaIo::IrqTimer2,
        gba::GbaIo::IrqTimer3, gba::GbaIo::IrqSerial, gba::GbaIo::IrqDma0,
        gba::GbaIo::IrqDma1, gba::GbaIo::IrqDma2, gba::GbaIo::IrqDma3,
        gba::GbaIo::IrqKeypad, gba::GbaIo::IrqCart,
    };
    for (uint16_t bit : sources) {
        gba::GbaIo io;
        io.write16(gba::IoReg::IME, 0x0001);
        io.write16(gba::IoReg::IE, bit);
        io.request_irq(bit);
        check_true(T, "source pends when enabled", io.irq_pending());
        check_eq(T, "source bit set exactly", io.if_reg(), bit);

        io.write16(gba::IoReg::IF, bit);
        check_false(T, "source cleared by ack", io.irq_pending());
    }
}

// Writing IE does not disturb IF and vice versa.
void test_ie_and_if_are_independent() {
    const char* T = "independent";
    gba::GbaIo io;
    io.write16(gba::IoReg::IE, 0xFFFF);
    io.request_irq(gba::GbaIo::IrqKeypad);
    check_eq(T, "IE write leaves IF alone", io.if_reg(), gba::GbaIo::IrqKeypad);
    check_eq(T, "IE holds the full mask", io.ie(), 0xFFFF);
}

// irq_pending reads the live IF register, so acknowledging mid-request
// sequence is reflected immediately.
void test_pending_reads_live_if() {
    const char* T = "live_if";
    gba::GbaIo io;
    io.write16(gba::IoReg::IME, 0x0001);
    io.write16(gba::IoReg::IE, gba::GbaIo::IrqTimer3);
    io.request_irq(gba::GbaIo::IrqTimer3);
    check_true(T, "pending before ack", io.irq_pending());
    io.write16(gba::IoReg::IF, gba::GbaIo::IrqTimer3);
    check_false(T, "not pending after ack", io.irq_pending());
}

// SIO completion raises the Serial IRQ when SIOCNT bit 14 is set — the
// device-driven path into request_irq used by the periodic IRQ trick.
void test_sio_completion_raises_serial_irq() {
    const char* T = "sio_serial";
    gba::GbaIo io;
    io.write16(gba::IoReg::SIOCNT, 0x4081u);  // internal clock, 8-bit, IRQ en
    io.tick_sio(600);                          // 512-cycle transfer
    check_true(T, "Serial bit set in IF", io.if_reg() & gba::GbaIo::IrqSerial);
    check_false(T, "SIO busy auto-cleared",
                io.read16(gba::IoReg::SIOCNT) & 0x0080u);

    // Without the IRQ-enable bit, completion still clears busy but stays quiet.
    gba::GbaIo io2;
    io2.write16(gba::IoReg::SIOCNT, 0x0081u);
    io2.tick_sio(600);
    check_false(T, "no Serial IRQ without bit 14",
                io2.if_reg() & gba::GbaIo::IrqSerial);
}

}  // namespace

int main() {
    test_fresh_state();
    test_request_irq_sets_if_bit();
    test_pending_requires_ie();
    test_pending_is_masked_intersection();
    test_pending_requires_ime();
    test_if_write1_clears_selected_bits();
    test_if_byte_write_clears_within_byte();
    test_request_irq_is_idempotent();
    test_all_irq_sources();
    test_ie_and_if_are_independent();
    test_pending_reads_live_if();
    test_sio_completion_raises_serial_irq();

    if (failures) {
        std::printf("irq_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("irq_tests: all checks passed\n");
    return 0;
}
