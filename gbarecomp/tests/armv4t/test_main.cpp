// armv4t_tests — ARM (32-bit) instruction set: decode + interpreter
// execution.
//
// Phase 1 deliverable. Feeds concrete ARM words through ArmDecoder and
// the interpreter, asserting register/memory/flag/PSR state. Covers the
// ARMv4T encoding families the GBA actually uses (ARM ARM A3):
//
//   data processing      (imm + shifted reg, flag setting, PC writes)
//   PSR transfer         (MRS / MSR with field masks, CPSR + SPSR)
//   multiply / long      (MUL, MLA, [SU]MULL, [SU]MLAL)
//   swap                 (SWP, SWPB)
//   single data transfer (imm/reg offsets, byte, post-index, writeback)
//   halfword transfer    (LDRH/STRH, LDRSB/LDRSH)
//   block transfer       (LDM/STM IA/DB, PC load, exception return)
//   branch / branch+link / branch-exchange (BX, interworking)
//   conditional execution and the always-NV space
//   software interrupt   (SWI)
//
// ARM pipeline rule: a read of R15 yields pc + 8 (ARM ARM A2.4.3), and
// STR of PC stores pc + 12 on ARMv4T. The interpreter's "signed/unsigned"
// multiply semantics, misaligned load rotation, and MSR field masking
// are all asserted here too.
//
// The external corpus (jsmolka/gba-tests, nba-emu/hw-test) remains the
// longer-term completeness bar for Phase 1 (see docs/ROADMAP.md); this
// suite pins the interpreter's behavior on hand-computed encodings in
// the meantime.

#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "arm_decode.h"
#include "arm_ir.h"
#include "bus.h"
#include "cpu_state.h"
#include "interpreter.h"

namespace {

struct FlatBus : armv4t::Bus {
    std::vector<uint8_t> mem;
    uint32_t base = 0;
    bool oob = false;

    FlatBus(std::size_t size, uint32_t base_addr = 0)
        : mem(size, 0), base(base_addr) {}

    bool in(uint32_t addr, std::size_t w) {
        if (addr < base) return false;
        std::size_t off = addr - base;
        return off + w <= mem.size();
    }

    uint8_t read8(uint32_t addr) override {
        if (!in(addr, 1)) { oob = true; return 0; }
        return mem[addr - base];
    }
    uint16_t read16(uint32_t addr) override {
        if (!in(addr, 2)) { oob = true; return 0; }
        const uint8_t* p = &mem[addr - base];
        return static_cast<uint16_t>(p[0] | (p[1] << 8));
    }
    uint32_t read32(uint32_t addr) override {
        if (!in(addr, 4)) { oob = true; return 0; }
        const uint8_t* p = &mem[addr - base];
        return static_cast<uint32_t>(p[0] | (p[1] << 8) |
                                     (p[2] << 16) | (p[3] << 24));
    }
    void write8(uint32_t addr, uint8_t v) override {
        if (!in(addr, 1)) { oob = true; return; }
        mem[addr - base] = v;
    }
    void write16(uint32_t addr, uint16_t v) override {
        if (!in(addr, 2)) { oob = true; return; }
        uint8_t* p = &mem[addr - base];
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    }
    void write32(uint32_t addr, uint32_t v) override {
        if (!in(addr, 4)) { oob = true; return; }
        uint8_t* p = &mem[addr - base];
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    }
};

armv4t::CPUState make_cpu() {
    armv4t::CPUState cpu{};
    cpu.cpsr.mode = static_cast<uint8_t>(armv4t::Mode::System);
    cpu.cpsr.t = false;
    cpu.thumb = false;
    return cpu;
}

// Lay `code` (ARM words) at code_base and step ARM instructions until
// the PC leaves the region, `max_steps` runs out, or the interpreter
// signals Swi/Undefined/NotImplemented. Returns the last Result.
armv4t::Interpreter::Result run_arm(armv4t::CPUState& cpu, FlatBus& bus,
                                    uint32_t code_base,
                                    const std::vector<uint32_t>& code,
                                    int max_steps) {
    for (std::size_t k = 0; k < code.size(); ++k) {
        bus.write32(code_base + static_cast<uint32_t>(k * 4), code[k]);
    }
    cpu.R[15] = code_base;
    auto last = armv4t::Interpreter::Result::Normal;
    int steps = 0;
    while (steps++ < max_steps) {
        uint32_t pc = cpu.R[15];
        if (pc < code_base || pc >= code_base + code.size() * 4) break;
        auto i = armv4t::ArmDecoder::decode(bus.read32(pc), pc);
        last = armv4t::Interpreter::step(cpu, bus, i);
        if (last == armv4t::Interpreter::Result::Undefined ||
            last == armv4t::Interpreter::Result::NotImplemented ||
            last == armv4t::Interpreter::Result::Swi) {
            break;
        }
    }
    return last;
}

int failures = 0;

void check_eq_u32(const char* test, const char* tag,
                  uint32_t got, uint32_t expect) {
    if (got != expect) {
        std::printf("FAIL %s: %s = 0x%08x (expected 0x%08x)\n",
                    test, tag, got, expect);
        ++failures;
    }
}

void check_bool(const char* test, const char* tag,
                bool got, bool expect) {
    if (got != expect) {
        std::printf("FAIL %s: %s = %d (expected %d)\n",
                    test, tag, got ? 1 : 0, expect ? 1 : 0);
        ++failures;
    }
}

// ────────────────────────────────────────────────────────────────────
// Data processing
// ────────────────────────────────────────────────────────────────────

void test_dp_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOV r0, #0xFF           E3A000FF
    // MOV r1, #0x80000000     E3A01480  (imm8=0x80 rot=4 → ROR by 8)
    std::vector<uint32_t> code = {0xE3A000FFu, 0xE3A01480u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_imm", "r0", cpu.R[0], 0xFF);
    check_eq_u32("dp_imm", "r1", cpu.R[1], 0x80000000u);
}

void test_dp_imm_carry() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOVS r0, #0x80000000   E3B00480 — rotation carry-out = bit 31.
    std::vector<uint32_t> code = {0xE3B00480u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_imm_carry", "r0", cpu.R[0], 0x80000000u);
    check_bool("dp_imm_carry", "N set", cpu.cpsr.n, true);
    check_bool("dp_imm_carry", "Z clear", cpu.cpsr.z, false);
    check_bool("dp_imm_carry", "C set (rot carry)", cpu.cpsr.c, true);
}

void test_dp_shifted_reg() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x10;
    // MOV r0, r1, LSL #2      E1A00101
    std::vector<uint32_t> code = {0xE1A00101u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_shifted_reg", "r0", cpu.R[0], 0x40);
}

void test_dp_shift_carry() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 3;
    // MOVS r0, r1, LSR #1     E1B000A1 — shifter carry-out = bit 0 of Rm.
    std::vector<uint32_t> code = {0xE1B000A1u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_shift_carry", "r0", cpu.R[0], 1);
    check_bool("dp_shift_carry", "C set (shifter carry)", cpu.cpsr.c, true);
}

void test_dp_add_sub() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 5;
    cpu.R[2] = 7;
    // ADD r0, r1, r2   E0810002 ; SUB r3, r1, r2   E0413002
    std::vector<uint32_t> code = {0xE0810002u, 0xE0413002u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_add_sub", "r0", cpu.R[0], 12);
    check_eq_u32("dp_add_sub", "r3", cpu.R[3], 0xFFFFFFFEu);
    check_bool("dp_add_sub", "C clear after SUB (borrow)", cpu.cpsr.c, false);
}

void test_dp_cmp_flags() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 5;
    // CMP r0, #5   E3500005 — equal: Z set, C set (no borrow).
    std::vector<uint32_t> code = {0xE3500005u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_bool("dp_cmp", "Z set", cpu.cpsr.z, true);
    check_bool("dp_cmp", "C set (no borrow)", cpu.cpsr.c, true);
}

void test_dp_overflow() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x7FFFFFFFu;
    // ADDS r0, r1, #1   E2910001 — 0x7FFFFFFF + 1 overflows.
    std::vector<uint32_t> code = {0xE2910001u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_overflow", "r0", cpu.R[0], 0x80000000u);
    check_bool("dp_overflow", "N set", cpu.cpsr.n, true);
    check_bool("dp_overflow", "V set", cpu.cpsr.v, true);
    check_bool("dp_overflow", "C clear", cpu.cpsr.c, false);
}

void test_dp_tst_rsb() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 5;
    // TST r0, #1 (r0=0 → Z)   E3100001 ; RSB r2, r1, #0   E2612000
    // (S=0 on the RSB so the TST's Z survives for the check.)
    std::vector<uint32_t> code = {0xE3100001u, 0xE2612000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_bool("dp_tst", "Z set", cpu.cpsr.z, true);
    check_eq_u32("dp_rsb", "r2", cpu.R[2], 0xFFFFFFFBu);
}

void test_dp_pc_relative() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // ADD r0, r15, #4 at 0x100: r0 = (0x100 + 8) + 4 = 0x10C.
    // ARM mode does NOT align PC reads (THUMB does).
    std::vector<uint32_t> code = {0xE28F0004u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_pc_relative", "r0", cpu.R[0], 0x10C);
}

void test_dp_mov_pc() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x108;
    // MOV pc, r1 at 0x100 → 0x108 (skips 0x104); MOV r1, #9 at 0x108.
    std::vector<uint32_t> code = {0xE1A0F001u, 0xE3A00001u, 0xE3A01009u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("dp_mov_pc", "r0 (skipped)", cpu.R[0], 0);
    check_eq_u32("dp_mov_pc", "r1", cpu.R[1], 9);
}

// ────────────────────────────────────────────────────────────────────
// Conditional execution
// ────────────────────────────────────────────────────────────────────

void test_cond_failed_skips() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOVEQ r0, #1 (Z=0 → not executed)  03A00001
    // MOV r1, #9                           E3A01009
    std::vector<uint32_t> code = {0x03A00001u, 0xE3A01009u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("cond_skip", "r0", cpu.R[0], 0);
    check_eq_u32("cond_skip", "r1", cpu.R[1], 9);
    check_bool("cond_skip", "PC advanced", cpu.R[15] >= 0x108, true);
}

void test_cond_failed_flags() {
    // A failed conditional S-bit op must not touch flags either.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.z = false;
    cpu.cpsr.c = true;
    cpu.cpsr.n = true;
    cpu.R[0] = 5;
    // MOVEQS r0, #0 (cond EQ, Z=0 → not executed)  03B00000
    // Executed it would set Z=1 / clear C from the rotation; skipped
    // it must leave all three flags as set above.
    std::vector<uint32_t> code = {0x03B00000u, 0xE3A01009u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("cond_failed_flags", "r0 untouched", cpu.R[0], 5);
    check_bool("cond_failed_flags", "Z untouched", cpu.cpsr.z, false);
    check_bool("cond_failed_flags", "C untouched", cpu.cpsr.c, true);
    check_bool("cond_failed_flags", "N untouched", cpu.cpsr.n, true);
}

void test_cond_branch_taken_fallthrough() {
    // BEQ taken: skips the MOV r0,#2 (imm24=0 → target = pc+8).
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    std::vector<uint32_t> code = {0xE3A00001u,   // MOV r0, #1
                                  0xE3500001u,   // CMP r0, #1
                                  0x0A000000u,   // BEQ +0
                                  0xE3A00002u,   // MOV r0, #2
                                  0xE3A01009u};  // MOV r1, #9
    run_arm(cpu, bus, 0x100, code, 16);
    check_eq_u32("cond_taken", "r0", cpu.R[0], 1);
    check_eq_u32("cond_taken", "r1", cpu.R[1], 9);

    // BNE not taken (Z=1): falls through to MOV r0,#2.
    auto cpu2 = make_cpu();
    FlatBus bus2(64 * 1024);
    std::vector<uint32_t> code2 = {0xE3A00001u, 0xE3500001u,
                                   0x1A000000u, 0xE3A00002u,
                                   0xE3A01009u};
    run_arm(cpu2, bus2, 0x100, code2, 16);
    check_eq_u32("cond_fallthrough", "r0", cpu2.R[0], 2);
    check_eq_u32("cond_fallthrough", "r1", cpu2.R[1], 9);
}

// ────────────────────────────────────────────────────────────────────
// Branch / BL / BX
// ────────────────────────────────────────────────────────────────────

void test_branch() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOV r0,#1 ; B +4 (target = 0x104+8+4 = 0x110) ; two skipped MOVs ;
    // MOV r1,#9 at 0x110.
    std::vector<uint32_t> code = {0xE3A00001u, 0xEA000001u,
                                  0xE3A00002u, 0xE3A00003u,
                                  0xE3A01009u};
    run_arm(cpu, bus, 0x100, code, 16);
    check_eq_u32("branch", "r0", cpu.R[0], 1);
    check_eq_u32("branch", "r1", cpu.R[1], 9);
}

void test_bl_link() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // BL +4 at 0x100: target 0x110, LR = 0x100 + 4 = 0x104.
    std::vector<uint32_t> code = {0xEB000001u, 0xE3A00002u,
                                  0xE3A00003u, 0xE3A01009u};
    run_arm(cpu, bus, 0x100, code, 16);
    check_eq_u32("bl", "lr", cpu.R[14], 0x104);
    check_eq_u32("bl", "r1", cpu.R[1], 9);
}

void test_bx_arm_keeps_arm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x108;   // even → stay in ARM state
    // BX r0 at 0x100 → 0x108 (skips 0x104); MOV r1,#9 at 0x108.
    std::vector<uint32_t> code = {0xE12FFF10u, 0xE3A00001u, 0xE3A01009u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("bx_arm", "r1", cpu.R[1], 9);
    check_bool("bx_arm", "T stays clear", cpu.cpsr.t, false);
}

void test_bx_thumb_switches() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x200 | 1u;   // odd → THUMB state, PC = 0x200
    // BX r0. Target lies outside the code region, so the run loop stops.
    std::vector<uint32_t> code = {0xE12FFF10u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_bool("bx_thumb", "T set", cpu.cpsr.t, true);
    check_bool("bx_thumb", "cpu.thumb set", cpu.thumb, true);
    check_eq_u32("bx_thumb", "pc", cpu.R[15], 0x200);
}

// ────────────────────────────────────────────────────────────────────
// Single data transfer
// ────────────────────────────────────────────────────────────────────

void test_ldr_str_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678u;
    cpu.R[1] = 0x1000;
    // STR r0, [r1, #4]   E5810004 ; LDR r2, [r1, #4]   E5912004
    std::vector<uint32_t> code = {0xE5810004u, 0xE5912004u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldr_str_imm", "mem", bus.read32(0x1004), 0x12345678u);
    check_eq_u32("ldr_str_imm", "r2", cpu.R[2], 0x12345678u);
}

void test_ldr_post_indexed() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    bus.write32(0x1000, 0xDEADBEEFu);
    // LDR r0, [r1], #4   E4910004 — post-indexed, always writeback.
    std::vector<uint32_t> code = {0xE4910004u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldr_post", "r0", cpu.R[0], 0xDEADBEEFu);
    check_eq_u32("ldr_post", "r1", cpu.R[1], 0x1004);
}

void test_ldr_pre_wb() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    bus.write32(0x1004, 0x55);
    // LDR r0, [r1, #4]!   E5B10004 — pre-indexed with W.
    std::vector<uint32_t> code = {0xE5B10004u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldr_pre_wb", "r0", cpu.R[0], 0x55);
    check_eq_u32("ldr_pre_wb", "r1", cpu.R[1], 0x1004);
}

void test_ldr_strb() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678u;
    cpu.R[1] = 0x1000;
    // STRB r0, [r1]   E5C10000 ; LDRB r2, [r1]   E5D12000
    std::vector<uint32_t> code = {0xE5C10000u, 0xE5D12000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldr_strb", "mem8", bus.read8(0x1000), 0x78);
    check_eq_u32("ldr_strb", "r2", cpu.R[2], 0x78);
}

void test_ldr_reg_offset_shifted() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    cpu.R[2] = 1;
    bus.write32(0x1004, 0xCAFE);
    // LDR r3, [r1, r2, LSL #2]   E7913102 — offset = 1 << 2 = 4.
    std::vector<uint32_t> code = {0xE7913102u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldr_reg_shift", "r3", cpu.R[3], 0xCAFE);
}

void test_ldr_unaligned_rotates() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    bus.write32(0x1000, 0x11223344u);
    // LDR r0, [r1, #1]   E5910001 — effective 0x1001: ARMv4T rotates.
    std::vector<uint32_t> code = {0xE5910001u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldr_unaligned", "r0", cpu.R[0], 0x44112233u);
}

void test_str_pc() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    // STR r15, [r0] at 0x100 stores pc + 12 = 0x10C (ARMv4T rule).
    std::vector<uint32_t> code = {0xE580F000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("str_pc", "mem", bus.read32(0x1000), 0x10C);
}

// ────────────────────────────────────────────────────────────────────
// Halfword / signed transfers
// ────────────────────────────────────────────────────────────────────

void test_halfword() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678u;
    cpu.R[1] = 0x1000;
    // STRH r0, [r1, #2]   E1C100B2 ; LDRH r2, [r1, #2]   E1D120B2
    std::vector<uint32_t> code = {0xE1C100B2u, 0xE1D120B2u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("halfword", "mem16", bus.read16(0x1002), 0x5678);
    check_eq_u32("halfword", "r2", cpu.R[2], 0x5678);
}

void test_ldrsb_ldrsh() {
    // Byte and halfword need separate addresses so the two loads don't
    // step on each other.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    bus.write8(0x1000, 0x80);
    // LDRSB r2, [r1]   E1D120D0
    std::vector<uint32_t> code = {0xE1D120D0u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldrsb", "r2", cpu.R[2], 0xFFFFFF80u);

    cpu.R[1] = 0x1010;
    bus.write16(0x1010, 0x8000u);
    // LDRSH r3, [r1]   E1D130F0
    std::vector<uint32_t> code2 = {0xE1D130F0u};
    run_arm(cpu, bus, 0x100, code2, 8);
    check_eq_u32("ldrsh", "r3", cpu.R[3], 0xFFFF8000u);
}

// ────────────────────────────────────────────────────────────────────
// Block transfer
// ────────────────────────────────────────────────────────────────────

void test_stmia() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    cpu.R[1] = 0xAA;
    cpu.R[2] = 0xBB;
    // STMIA r0!, {r1, r2}   E8A00006
    std::vector<uint32_t> code = {0xE8A00006u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("stmia", "mem0", bus.read32(0x1000), 0xAA);
    check_eq_u32("stmia", "mem1", bus.read32(0x1004), 0xBB);
    check_eq_u32("stmia", "r0", cpu.R[0], 0x1008);
}

void test_ldmia() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    bus.write32(0x1000, 0xAA);
    bus.write32(0x1004, 0xBB);
    // LDMIA r0!, {r3, r4}   E8B00018
    std::vector<uint32_t> code = {0xE8B00018u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldmia", "r3", cpu.R[3], 0xAA);
    check_eq_u32("ldmia", "r4", cpu.R[4], 0xBB);
    check_eq_u32("ldmia", "r0", cpu.R[0], 0x1008);
}

void test_stmdb() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[13] = 0x1000;
    cpu.R[0] = 1;
    cpu.R[1] = 2;
    cpu.R[2] = 3;
    cpu.R[3] = 4;
    // STMDB sp!, {r0-r3}   E92D000F — start 0xFF0, SP = 0xFF0 after.
    std::vector<uint32_t> code = {0xE92D000Fu};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("stmdb", "mem_r0", bus.read32(0xFF0), 1);
    check_eq_u32("stmdb", "mem_r3", bus.read32(0xFFC), 4);
    check_eq_u32("stmdb", "sp", cpu.R[13], 0xFF0);
}

void test_ldm_pc() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    bus.write32(0x1000, 0xAA);
    bus.write32(0x1004, 0x108);   // PC target: MOV r3,#9 below
    // LDMIA r0!, {r1, pc}   E8B08002 ; pad ; MOV r3,#9 at 0x108.
    // (r3, not r1, so the landing instruction doesn't clobber the
    // just-loaded r1.)
    std::vector<uint32_t> code = {0xE8B08002u, 0xE1A00000u, 0xE3A03009u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldm_pc", "r1", cpu.R[1], 0xAA);
    check_eq_u32("ldm_pc", "r0", cpu.R[0], 0x1008);
    check_eq_u32("ldm_pc", "r3 after landing", cpu.R[3], 9);
}

void test_stm_user_bank() {
    // STM with S-bit (^) in a privileged mode stores the USER bank
    // registers, not the current mode's. Pin the user SP explicitly.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.mode = static_cast<uint8_t>(armv4t::Mode::IRQ);
    cpu.R[0] = 0x1000;
    cpu.R[13] = 0x4444;                          // current (IRQ) SP
    cpu.banked_sp[armv4t::Bank_User] = 0x77;     // user-bank SP
    // STMIA r0!, {sp}^   E8E02000 — S-bit → stores the user SP.
    std::vector<uint32_t> code = {0xE8E02000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("stm_user", "mem (user sp)", bus.read32(0x1000), 0x77);
    check_eq_u32("stm_user", "r0", cpu.R[0], 0x1004);
    check_eq_u32("stm_user", "irq sp untouched", cpu.R[13], 0x4444);
}

void test_stm_empty_list() {
    // Empty register list on STM = single store of PC+12 (ARMv4T).
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    // STMIA r0!, {}   E8A00000
    std::vector<uint32_t> code = {0xE8A00000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("stm_empty", "mem (pc+12)", bus.read32(0x1000), 0x10C);
    check_eq_u32("stm_empty", "r0 (base+0x40)", cpu.R[0], 0x1040);
}

void test_ldm_empty_list() {
    // Empty register list on LDM = single load into PC.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    bus.write32(0x1000, 0x200);
    // LDMIA r0!, {}   E8B00000 — PC = mem[0x1000], r0 = base + 0x40.
    std::vector<uint32_t> code = {0xE8B00000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldm_empty", "pc", cpu.R[15], 0x200);
    check_eq_u32("ldm_empty", "r0 (base+0x40)", cpu.R[0], 0x1040);
}

void test_ldm_exception_return() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.mode = static_cast<uint8_t>(armv4t::Mode::IRQ);
    cpu.R[13] = 0x1000;
    cpu.banked_sp[armv4t::Bank_IRQ] = 0x1000;
    // SPSR_irq: mode = System (0x1F), I cleared.
    cpu.banked_spsr[armv4t::Bank_IRQ] = 0x1Fu;
    bus.write32(0xFEC, 0x11);
    bus.write32(0xFF0, 0x22);
    bus.write32(0xFF4, 0x33);
    bus.write32(0xFF8, 0x44);
    bus.write32(0xFFC, 0x200);
    // LDMFD sp!, {r0-r3, pc}^   E97D800F — S-bit exception return.
    std::vector<uint32_t> code = {0xE97D800Fu};
    auto result = run_arm(cpu, bus, 0x100, code, 8);
    check_bool("ldm_exc_return", "returns ExceptionReturn",
               result == armv4t::Interpreter::Result::ExceptionReturn, true);
    check_eq_u32("ldm_exc_return", "r0", cpu.R[0], 0x11);
    check_eq_u32("ldm_exc_return", "r1", cpu.R[1], 0x22);
    check_eq_u32("ldm_exc_return", "r2", cpu.R[2], 0x33);
    check_eq_u32("ldm_exc_return", "r3", cpu.R[3], 0x44);
    check_eq_u32("ldm_exc_return", "pc", cpu.R[15], 0x200);
    check_eq_u32("ldm_exc_return", "mode restored", cpu.cpsr.mode, 0x1F);
    check_bool("ldm_exc_return", "I cleared", cpu.cpsr.i, false);
    check_bool("ldm_exc_return", "T clear", cpu.cpsr.t, false);
}

// ────────────────────────────────────────────────────────────────────
// Multiply / multiply-long
// ────────────────────────────────────────────────────────────────────

void test_mul() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 6;
    cpu.R[2] = 7;
    // MUL r0, r1, r2   E0000291
    std::vector<uint32_t> code = {0xE0000291u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("mul", "r0", cpu.R[0], 42);
}

void test_muls_zero_flag() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x80000000u;
    cpu.R[2] = 2;
    // MULS r0, r1, r2   E0100291 — product 0 → Z set.
    std::vector<uint32_t> code = {0xE0100291u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("muls", "r0", cpu.R[0], 0);
    check_bool("muls", "Z set", cpu.cpsr.z, true);
}

void test_mla() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 6;
    cpu.R[2] = 7;
    cpu.R[3] = 100;
    // MLA r0, r1, r2, r3   E0203291 — r0 = 6*7 + 100 = 142.
    std::vector<uint32_t> code = {0xE0203291u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("mla", "r0", cpu.R[0], 142);
}

void test_umull() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[2] = 0x00010000u;
    cpu.R[3] = 0x00020000u;
    // UMULL r0, r1, r2, r3   E0810392 — product = 2^33.
    // RdLo=r0, RdHi=r1, Rm=r2, Rs=r3.
    std::vector<uint32_t> code = {0xE0810392u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("umull", "lo r0", cpu.R[0], 0);
    check_eq_u32("umull", "hi r1", cpu.R[1], 2);
}

void test_smull() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[2] = 0xFFFFFFFEu;   // -2
    cpu.R[3] = 3;
    // SMULL r0, r1, r2, r3   E0C10392 — (-2)*3 = -6.
    std::vector<uint32_t> code = {0xE0C10392u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("smull", "lo r0", cpu.R[0], 0xFFFFFFFAu);
    check_eq_u32("smull", "hi r1", cpu.R[1], 0xFFFFFFFFu);
}

void test_smlal() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 1;   // accumulator low (RdLo)
    cpu.R[1] = 0;   // accumulator high (RdHi)
    cpu.R[2] = 0xFFFFFFFEu;   // -2
    cpu.R[3] = 3;
    // SMLAL r0, r1, r2, r3   E0E10392 — acc 1 + (-6) = -5.
    std::vector<uint32_t> code = {0xE0E10392u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("smlal", "lo r0", cpu.R[0], 0xFFFFFFFBu);
    check_eq_u32("smlal", "hi r1", cpu.R[1], 0xFFFFFFFFu);
}

void test_umlal() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 1;   // accumulator low
    cpu.R[1] = 0;   // accumulator high
    cpu.R[2] = 0x00010000u;
    cpu.R[3] = 0x00020000u;
    // UMLAL r0, r1, r2, r3   E0A10392 — 1 + 2^33 = 0x2_0000_0001.
    std::vector<uint32_t> code = {0xE0A10392u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("umlal", "lo r0", cpu.R[0], 1);
    check_eq_u32("umlal", "hi r1", cpu.R[1], 2);
}

// ────────────────────────────────────────────────────────────────────
// Swap
// ────────────────────────────────────────────────────────────────────

void test_swap() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0xAA;
    cpu.R[2] = 0x1000;
    bus.write32(0x1000, 0x55);
    // SWP r0, r1, [r2]   E1020091
    std::vector<uint32_t> code = {0xE1020091u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("swp", "r0 (old)", cpu.R[0], 0x55);
    check_eq_u32("swp", "mem (new)", bus.read32(0x1000), 0xAA);
}

void test_swapb() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0xAA;
    cpu.R[2] = 0x1000;
    bus.write8(0x1000, 0x55);
    // SWPB r0, r1, [r2]   E1420091
    std::vector<uint32_t> code = {0xE1420091u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("swpb", "r0 (old)", cpu.R[0], 0x55);
    check_eq_u32("swpb", "mem8 (new)", bus.read8(0x1000), 0xAA);
}

// ────────────────────────────────────────────────────────────────────
// PSR transfer
// ────────────────────────────────────────────────────────────────────

void test_mrs_cpsr_pack() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.n = true; cpu.cpsr.z = true; cpu.cpsr.c = true; cpu.cpsr.v = true;
    // MRS r0, CPSR   E10F0000 — System mode 0x1F, flags set.
    std::vector<uint32_t> code = {0xE10F0000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("mrs_cpsr", "r0", cpu.R[0], 0xF000001Fu);
}

void test_mrs_msr_spsr() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.mode = static_cast<uint8_t>(armv4t::Mode::IRQ);
    cpu.banked_spsr[armv4t::Bank_IRQ] = 0;
    cpu.R[1] = 0xAAAAAAAAu;
    // MSR SPSR_f, r1   E168F001 — flags byte into SPSR_irq.
    // MRS r0, SPSR      E14F0000 — read it back.
    std::vector<uint32_t> code = {0xE168F001u, 0xE14F0000u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("spsr", "r0", cpu.R[0], 0xAA000000u);
}

void test_msr_cpsr_flags() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0xA0000000u;   // N + C
    // MSR CPSR_f, r1   E128F001 — flags only; mode untouched.
    std::vector<uint32_t> code = {0xE128F001u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_bool("msr_flags", "N set", cpu.cpsr.n, true);
    check_bool("msr_flags", "Z clear", cpu.cpsr.z, false);
    check_bool("msr_flags", "C set", cpu.cpsr.c, true);
    check_bool("msr_flags", "V clear", cpu.cpsr.v, false);
    check_eq_u32("msr_flags", "mode untouched", cpu.cpsr.mode, 0x1F);
}

void test_msr_cpsr_control_bank_swap() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.mode = static_cast<uint8_t>(armv4t::Mode::IRQ);
    cpu.R[13] = 0x3000;
    cpu.banked_sp[armv4t::Bank_IRQ] = 0x3000;
    cpu.banked_sp[armv4t::Bank_Supervisor] = 0x4000;
    cpu.R[1] = 0x13;   // Supervisor mode, I/F/T clear
    // MSR CPSR_c, r1   E121F001 — control byte: mode change + bank swap.
    std::vector<uint32_t> code = {0xE121F001u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("msr_control", "mode", cpu.cpsr.mode, 0x13);
    check_bool("msr_control", "I clear", cpu.cpsr.i, false);
    check_bool("msr_control", "T clear", cpu.cpsr.t, false);
    check_eq_u32("msr_control", "SP banked", cpu.R[13], 0x4000);
}

void test_msr_user_mode_restriction() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.cpsr.mode = static_cast<uint8_t>(armv4t::Mode::User);
    cpu.R[1] = 0x13;
    // MSR CPSR_c, r1   E121F001 — User mode may not touch control byte.
    std::vector<uint32_t> code = {0xE121F001u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_eq_u32("msr_user", "mode unchanged", cpu.cpsr.mode, 0x10);
}

void test_msr_cpsr_flags_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MSR CPSR_f, #0xA0000000   E328F4A0 (imm8=0xA0 rot=4 → ROR by 8).
    std::vector<uint32_t> code = {0xE328F4A0u};
    run_arm(cpu, bus, 0x100, code, 8);
    check_bool("msr_imm", "N set", cpu.cpsr.n, true);
    check_bool("msr_imm", "C set", cpu.cpsr.c, true);
    check_bool("msr_imm", "Z clear", cpu.cpsr.z, false);
}

// ────────────────────────────────────────────────────────────────────
// Software interrupt
// ────────────────────────────────────────────────────────────────────

void test_swi() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // SWI #0x123456   EF123456
    std::vector<uint32_t> code = {0xEF123456u};
    auto result = run_arm(cpu, bus, 0x100, code, 8);
    check_bool("swi", "returns Swi",
               result == armv4t::Interpreter::Result::Swi, true);
    // The interpreter signals Swi without advancing PC; the runtime
    // exception entry computes the return address.
    check_eq_u32("swi", "pc stays at instruction", cpu.R[15], 0x100);
}

// ────────────────────────────────────────────────────────────────────
// Decoder-level field checks
// ────────────────────────────────────────────────────────────────────

void test_decode_branch_fields() {
    auto b = armv4t::ArmDecoder::decode(0xEA000001u, 0x100);
    check_bool("dec_b", "op is B", b.op == armv4t::IrOp::B, true);
    check_bool("dec_b", "is_branch", b.is_branch, true);
    check_eq_u32("dec_b", "target", b.branch_target, 0x10C);
    auto bl = armv4t::ArmDecoder::decode(0xEB000001u, 0x100);
    check_bool("dec_bl", "op is BL", bl.op == armv4t::IrOp::BL, true);
    check_bool("dec_bl", "branch_link", bl.branch_link, true);
    check_eq_u32("dec_bl", "target", bl.branch_target, 0x10C);
}

void test_decode_bx_fields() {
    auto bx = armv4t::ArmDecoder::decode(0xE12FFF10u, 0x100);
    check_bool("dec_bx", "op is BX", bx.op == armv4t::IrOp::BX, true);
    check_eq_u32("dec_bx", "rm", bx.rm, 0);
    check_bool("dec_bx", "branch_exchange", bx.branch_exchange, true);
    check_bool("dec_bx", "not return (rm != lr)", bx.is_return, false);
    auto bx_lr = armv4t::ArmDecoder::decode(0xE12FFF1Eu, 0x100);
    check_bool("dec_bx_lr", "is_return", bx_lr.is_return, true);
}

void test_decode_ldr_fields() {
    auto pre = armv4t::ArmDecoder::decode(0xE5912004u, 0x100);
    check_bool("dec_ldr", "op is LDR", pre.op == armv4t::IrOp::LDR, true);
    check_eq_u32("dec_ldr", "rn", pre.mem.rn, 1);
    check_eq_u32("dec_ldr", "imm_offset", pre.mem.imm_offset, 4);
    check_bool("dec_ldr", "pre_indexed", pre.mem.pre_indexed, true);
    check_bool("dec_ldr", "add", pre.mem.add, true);
    check_bool("dec_ldr", "no writeback", pre.mem.writeback, false);
    check_bool("dec_ldr", "imm form", pre.mem.by_register, false);

    auto post = armv4t::ArmDecoder::decode(0xE4910004u, 0x100);
    check_bool("dec_ldr_post", "not pre_indexed", post.mem.pre_indexed, false);
    check_bool("dec_ldr_post", "writeback (post)", post.mem.writeback, true);

    auto reg = armv4t::ArmDecoder::decode(0xE7913102u, 0x100);
    check_bool("dec_ldr_reg", "register form", reg.mem.by_register, true);
    check_eq_u32("dec_ldr_reg", "offset rm", reg.mem.reg_offset.rm, 2);
    check_eq_u32("dec_ldr_reg", "shift imm", reg.mem.reg_offset.imm_or_rs, 2);
    check_bool("dec_ldr_reg", "LSL type",
               reg.mem.reg_offset.type == armv4t::ShiftType::LSL, true);
}

void test_decode_dp_fields() {
    auto imm = armv4t::ArmDecoder::decode(0xE3A00480u, 0x100);
    check_bool("dec_dp", "op is MOV", imm.op == armv4t::IrOp::MOV, true);
    check_bool("dec_dp", "imm form", imm.op2.kind == armv4t::Op2::Kind::Imm,
               true);
    check_eq_u32("dec_dp", "rotated imm value", imm.op2.imm_value,
                 0x80000000u);

    auto rrx = armv4t::ArmDecoder::decode(0xE1A00061u, 0x100);
    check_bool("dec_rrx", "shifted form",
               rrx.op2.kind == armv4t::Op2::Kind::Shifted, true);
    check_bool("dec_rrx", "ROR #0 maps to RRX",
               rrx.op2.shifted.type == armv4t::ShiftType::RRX, true);
}

void test_decode_psr_fields() {
    auto mrs = armv4t::ArmDecoder::decode(0xE10F0000u, 0x100);
    check_bool("dec_mrs", "op is MRS", mrs.op == armv4t::IrOp::MRS, true);
    check_bool("dec_mrs", "cpsr variant", mrs.psr.spsr, false);
    auto mrs_spsr = armv4t::ArmDecoder::decode(0xE14F0000u, 0x100);
    check_bool("dec_mrs_spsr", "spsr variant", mrs_spsr.psr.spsr, true);
    auto msr = armv4t::ArmDecoder::decode(0xE128F001u, 0x100);
    check_bool("dec_msr", "op is MSR", msr.op == armv4t::IrOp::MSR, true);
    check_eq_u32("dec_msr", "flags mask", msr.psr.mask, 8);
    check_bool("dec_msr", "cpsr variant", msr.psr.spsr, false);
}

void test_decode_mul_fields() {
    auto mul = armv4t::ArmDecoder::decode(0xE0000291u, 0x100);
    check_bool("dec_mul", "op is MUL", mul.op == armv4t::IrOp::MUL, true);
    check_eq_u32("dec_mul", "rd", mul.rd, 0);
    check_eq_u32("dec_mul", "rs", mul.rs, 2);
    check_eq_u32("dec_mul", "rm", mul.rm, 1);

    auto umull = armv4t::ArmDecoder::decode(0xE0810392u, 0x100);
    check_bool("dec_umull", "op is UMULL",
               umull.op == armv4t::IrOp::UMULL, true);
    check_eq_u32("dec_umull", "rd (RdHi)", umull.rd, 1);
    check_eq_u32("dec_umull", "rn (RdLo)", umull.rn, 0);
    check_eq_u32("dec_umull", "rs", umull.rs, 3);
    check_eq_u32("dec_umull", "rm", umull.rm, 2);
}

void test_decode_swap_fields() {
    auto swp = armv4t::ArmDecoder::decode(0xE1020091u, 0x100);
    check_bool("dec_swp", "op is SWP", swp.op == armv4t::IrOp::SWP, true);
    check_eq_u32("dec_swp", "rn", swp.rn, 2);
    check_eq_u32("dec_swp", "rd", swp.rd, 0);
    check_eq_u32("dec_swp", "rm", swp.rm, 1);
    auto swpb = armv4t::ArmDecoder::decode(0xE1420091u, 0x100);
    check_bool("dec_swpb", "op is SWPB",
               swpb.op == armv4t::IrOp::SWPB, true);
}

void test_decode_block_fields() {
    auto stm = armv4t::ArmDecoder::decode(0xE8A00006u, 0x100);
    check_bool("dec_stm", "op is STM", stm.op == armv4t::IrOp::STM, true);
    check_eq_u32("dec_stm", "rn", stm.block.rn, 0);
    check_bool("dec_stm", "add", stm.block.add, true);
    // IA mode: P=0, U=1 — first register goes to the base address.
    check_bool("dec_stm", "not pre_indexed (IA)", stm.block.pre_indexed, false);
    check_bool("dec_stm", "writeback", stm.block.writeback, true);
    check_bool("dec_stm", "not load", stm.block.load, false);
    check_eq_u32("dec_stm", "reg_list", stm.block.reg_list, 6);

    auto ldm = armv4t::ArmDecoder::decode(0xE97D800Fu, 0x100);
    check_bool("dec_ldm", "op is LDM", ldm.op == armv4t::IrOp::LDM, true);
    check_eq_u32("dec_ldm", "rn", ldm.block.rn, 13);
    check_bool("dec_ldm", "s_bit", ldm.block.s_bit, true);
    check_bool("dec_ldm", "load", ldm.block.load, true);
    check_bool("dec_ldm", "is_return (pc in list)", ldm.is_return, true);
    check_eq_u32("dec_ldm", "reg_list", ldm.block.reg_list, 0x800F);
}

}  // namespace

int main() {
    test_dp_imm();
    test_dp_imm_carry();
    test_dp_shifted_reg();
    test_dp_shift_carry();
    test_dp_add_sub();
    test_dp_cmp_flags();
    test_dp_overflow();
    test_dp_tst_rsb();
    test_dp_pc_relative();
    test_dp_mov_pc();
    test_cond_failed_skips();
    test_cond_failed_flags();
    test_cond_branch_taken_fallthrough();
    test_branch();
    test_bl_link();
    test_bx_arm_keeps_arm();
    test_bx_thumb_switches();
    test_ldr_str_imm();
    test_ldr_post_indexed();
    test_ldr_pre_wb();
    test_ldr_strb();
    test_ldr_reg_offset_shifted();
    test_ldr_unaligned_rotates();
    test_str_pc();
    test_halfword();
    test_ldrsb_ldrsh();
    test_stmia();
    test_ldmia();
    test_stmdb();
    test_ldm_pc();
    test_stm_user_bank();
    test_stm_empty_list();
    test_ldm_empty_list();
    test_ldm_exception_return();
    test_mul();
    test_muls_zero_flag();
    test_mla();
    test_umull();
    test_smull();
    test_smlal();
    test_umlal();
    test_swap();
    test_swapb();
    test_mrs_cpsr_pack();
    test_mrs_msr_spsr();
    test_msr_cpsr_flags();
    test_msr_cpsr_control_bank_swap();
    test_msr_user_mode_restriction();
    test_msr_cpsr_flags_imm();
    test_swi();
    test_decode_branch_fields();
    test_decode_bx_fields();
    test_decode_ldr_fields();
    test_decode_dp_fields();
    test_decode_psr_fields();
    test_decode_mul_fields();
    test_decode_swap_fields();
    test_decode_block_fields();

    if (failures) {
        std::printf("\narmv4t_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("armv4t_tests: all checks passed\n");
    return 0;
}
