// thumb_tests — THUMB instruction set: decode + interpreter execution.
//
// Phase 1 deliverable. Feeds concrete THUMB halfwords through
// ThumbDecoder and the interpreter, asserting register/memory/flag
// state. Covers all 19 THUMB formats of the ARM ARM A4.1 encoding
// table:
//
//   fmt 1  shift by immediate (LSL/LSR/ASR)
//   fmt 2  add/sub with register or 3-bit immediate
//   fmt 3  MOV/CMP/ADD/SUB with 8-bit immediate
//   fmt 4  ALU register-register (16 ops incl. shift-by-register)
//   fmt 5  hi-register ADD/CMP/MOV + BX
//   fmt 6  PC-relative LDR
//   fmt 7  LDR/STR/LDRB/STRB with register offset
//   fmt 8  STRH/LDRH/LDRSB/LDRSH with register offset
//   fmt 9  LDR/STR/LDRB/STRB with immediate offset
//   fmt 10 LDRH/STRH with immediate offset
//   fmt 11 SP-relative LDR/STR
//   fmt 12 ADD Rd, PC|SP, #imm
//   fmt 13 ADD/SUB SP, #imm
//   fmt 14 PUSH/POP
//   fmt 15 LDMIA/STMIA
//   fmt 16 conditional branch
//   fmt 17 SWI
//   fmt 18 unconditional branch
//   fmt 19 BL (two-halfword pair)
//
// THUMB pipeline rule: a read of R15 yields pc + 4, and PC-relative
// addresses force bits[1:0] to zero (ARM ARM A2.4 / A4.1.6).

#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "arm_ir.h"
#include "bus.h"
#include "cpu_state.h"
#include "interpreter.h"
#include "thumb_decode.h"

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
    cpu.cpsr.t = true;
    cpu.thumb = true;
    return cpu;
}

// Lay `code` at code_base and step THUMB instructions until the PC
// leaves the region, `max_steps` runs out, or the interpreter signals
// Swi/Undefined/NotImplemented. Returns the last Result.
armv4t::Interpreter::Result run_thumb(armv4t::CPUState& cpu, FlatBus& bus,
                                      uint32_t code_base,
                                      const std::vector<uint16_t>& code,
                                      int max_steps) {
    for (std::size_t k = 0; k < code.size(); ++k) {
        bus.write16(code_base + static_cast<uint32_t>(k * 2), code[k]);
    }
    cpu.R[15] = code_base;
    auto last = armv4t::Interpreter::Result::Normal;
    int steps = 0;
    while (steps++ < max_steps) {
        uint32_t pc = cpu.R[15];
        if (pc < code_base || pc >= code_base + code.size() * 2) break;
        auto i = armv4t::ThumbDecoder::decode(bus.read16(pc), pc);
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
// fmt 1 — shift by immediate
// ────────────────────────────────────────────────────────────────────

void test_lsl_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x10;
    // LSL r0, r1, #2   = 000 00 00010 001 000 = 0x0088
    std::vector<uint16_t> code = {0x0088};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("lsl_imm", "r0", cpu.R[0], 0x40);
    check_bool("lsl_imm", "N clear", cpu.cpsr.n, false);
    check_bool("lsl_imm", "Z clear", cpu.cpsr.z, false);
}

void test_lsr_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x10;
    // LSR r0, r1, #1   = 000 01 00001 001 000 = 0x0848
    std::vector<uint16_t> code = {0x0848};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("lsr_imm", "r0", cpu.R[0], 0x08);
}

void test_asr_imm_sign_extends() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0xFFFFFFF0;
    // ASR r0, r1, #1   = 000 10 00001 001 000 = 0x1048
    std::vector<uint16_t> code = {0x1048};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("asr_imm", "r0", cpu.R[0], 0xFFFFFFF8);
    check_bool("asr_imm", "N set", cpu.cpsr.n, true);
}

// ────────────────────────────────────────────────────────────────────
// fmt 2 — add/sub register or immediate-3
// ────────────────────────────────────────────────────────────────────

void test_add_sub_register() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 5;
    cpu.R[2] = 7;
    // ADD r0, r1, r2   = 00011 0 0 010 001 000 = 0x1888
    // SUB r3, r1, r2   = 00011 0 1 010 001 011 = 0x1A8B
    std::vector<uint16_t> code = {0x1888, 0x1A8B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("add_sub_register", "r0", cpu.R[0], 12);
    check_eq_u32("add_sub_register", "r3", cpu.R[3], 0xFFFFFFFE);
}

void test_add_sub_imm3() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 5;
    // ADD r0, r1, #3   = 00011 1 0 011 001 000 = 0x1CC8
    // SUB r3, r1, #3   = 00011 1 1 011 001 011 = 0x1ECB
    std::vector<uint16_t> code = {0x1CC8, 0x1ECB};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("add_sub_imm3", "r0", cpu.R[0], 8);
    check_eq_u32("add_sub_imm3", "r3", cpu.R[3], 2);
}

// ────────────────────────────────────────────────────────────────────
// fmt 3 — MOV/CMP/ADD/SUB with imm8
// ────────────────────────────────────────────────────────────────────

void test_alu_imm8() {
    // CMP is checked immediately after, before a later flag-writing op
    // overwrites the condition flags.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOV r0, #5  0x2005 ; CMP r0, #5  0x2805
    std::vector<uint16_t> code = {0x2005, 0x2805};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_imm8", "r0", cpu.R[0], 5);
    check_bool("alu_imm8", "Z from CMP", cpu.cpsr.z, true);

    // ADD r0, #10 0x300A ; SUB r0, #3  0x3803
    auto cpu2 = make_cpu();
    FlatBus bus2(64 * 1024);
    std::vector<uint16_t> code2 = {0x300A, 0x3803};
    run_thumb(cpu2, bus2, 0x100, code2, 8);
    check_eq_u32("alu_imm8", "r0 after add/sub", cpu2.R[0], 7);
}

// ────────────────────────────────────────────────────────────────────
// fmt 4 — ALU register-register
// ────────────────────────────────────────────────────────────────────

void test_alu_reg_and() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0xFF;
    cpu.R[1] = 0x0F;
    // AND r0, r1  0x4008
    std::vector<uint16_t> code = {0x4008};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_reg_and", "r0", cpu.R[0], 0x0F);
}

void test_alu_reg_shift_by_register() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 1;
    cpu.R[1] = 4;
    // LSL r0, r1 (by register)  0x4088
    std::vector<uint16_t> code = {0x4088};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_reg_lsl", "r0", cpu.R[0], 0x10);

    cpu.R[0] = 0x18;
    cpu.R[1] = 4;
    // ROR r0, r1 (by register)  0x41C8
    std::vector<uint16_t> code2 = {0x41C8};
    run_thumb(cpu, bus, 0x100, code2, 8);
    check_eq_u32("alu_reg_ror", "r0", cpu.R[0], 0x80000001u);

    // LSR/ASR by register share the shift-by-register decode path that
    // was the site of a past decoder bug — cheap insurance to cover it.
    cpu.R[0] = 0x10;
    cpu.R[1] = 4;
    // LSR r0, r1 (by register)  0x40C8
    std::vector<uint16_t> code3 = {0x40C8};
    run_thumb(cpu, bus, 0x100, code3, 8);
    check_eq_u32("alu_reg_lsr", "r0", cpu.R[0], 1);

    cpu.R[0] = 0x80000000u;
    cpu.R[1] = 4;
    // ASR r0, r1 (by register)  0x4108
    std::vector<uint16_t> code4 = {0x4108};
    run_thumb(cpu, bus, 0x100, code4, 8);
    check_eq_u32("alu_reg_asr", "r0", cpu.R[0], 0xF8000000u);
}

void test_alu_reg_neg() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x7E;
    // NEG r0, r1  0x4248
    std::vector<uint16_t> code = {0x4248};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_reg_neg", "r0", cpu.R[0], 0xFFFFFF82u);
}

void test_alu_reg_mul() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 6;
    cpu.R[1] = 7;
    // MUL r0, r1  0x4348
    std::vector<uint16_t> code = {0x4348};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_reg_mul", "r0", cpu.R[0], 42);
}

void test_alu_reg_adc_sbc() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 5;
    cpu.R[1] = 7;
    // SUB r0, r0, #0  (sets C)  0x1E00
    // ADC r0, r1      0x4148
    std::vector<uint16_t> code = {0x1E00, 0x4148};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_reg_adc", "r0", cpu.R[0], 13);

    cpu.R[0] = 5;
    cpu.R[1] = 7;
    // SUB r0, r0, #0  (sets C)  0x1E00
    // SBC r0, r1      0x4188
    std::vector<uint16_t> code2 = {0x1E00, 0x4188};
    run_thumb(cpu, bus, 0x100, code2, 8);
    check_eq_u32("alu_reg_sbc", "r0", cpu.R[0], 0xFFFFFFFEu);
}

void test_alu_reg_mvn() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0;
    // MVN r0, r1  0x43C8
    std::vector<uint16_t> code = {0x43C8};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("alu_reg_mvn", "r0", cpu.R[0], 0xFFFFFFFFu);
    check_bool("alu_reg_mvn", "N set", cpu.cpsr.n, true);
}

// ────────────────────────────────────────────────────────────────────
// fmt 5 — hi-register ops + BX
// ────────────────────────────────────────────────────────────────────

void test_hi_reg_add_mov() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 5;
    cpu.R[8] = 10;
    // ADD r8, r1  0x4488
    // MOV r0, r8  0x4640
    std::vector<uint16_t> code = {0x4488, 0x4640};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("hi_reg_add", "r8", cpu.R[8], 15);
    check_eq_u32("hi_reg_mov", "r0", cpu.R[0], 15);
}

void test_bx_thumb_keeps_thumb_state() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x108 | 1u;   // THUMB target (bit 0 set)
    // BX r1  0x4708 ; pad ; MOV r0, #7 at 0x108
    std::vector<uint16_t> code = {0x4708, 0x2000, 0x2000, 0x2000, 0x2007};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("bx_thumb", "r0", cpu.R[0], 7);
    check_bool("bx_thumb", "T stays set", cpu.cpsr.t, true);
}

void test_bx_lr() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[14] = 0x105;   // odd address → stays in THUMB, PC = 0x104
    // BX lr  0x4770 ; pad ; MOV r0, #9 at 0x104
    std::vector<uint16_t> code = {0x4770, 0x2000, 0x2009};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("bx_lr", "r0", cpu.R[0], 9);
    check_bool("bx_lr", "T stays set", cpu.cpsr.t, true);
}

// ────────────────────────────────────────────────────────────────────
// fmt 6 — PC-relative LDR
// ────────────────────────────────────────────────────────────────────

void test_pc_rel_ldr() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // LDR r0, [PC, #4] at 0x100: base = (0x100 + 4) & ~3 = 0x104, +4 → 0x108.
    bus.write32(0x108, 0xDEADBEEFu);
    std::vector<uint16_t> code = {0x4801};   // 01001 000 00000001
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("pc_rel_ldr", "r0", cpu.R[0], 0xDEADBEEFu);
}

// ────────────────────────────────────────────────────────────────────
// fmt 7 — LDR/STR with register offset
// ────────────────────────────────────────────────────────────────────

void test_ldstr_reg_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678;
    cpu.R[1] = 0x1000;
    cpu.R[2] = 4;
    // STR r0, [r1, r2]  0x5088 ; LDR r3, [r1, r2]  0x588B
    std::vector<uint16_t> code = {0x5088, 0x588B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldstr_reg_offset", "mem", bus.read32(0x1004), 0x12345678);
    check_eq_u32("ldstr_reg_offset", "r3", cpu.R[3], 0x12345678);
}

void test_ldstrb_reg_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678;
    cpu.R[1] = 0x1000;
    cpu.R[2] = 4;
    // STRB r0, [r1, r2]  0x5488 ; LDRB r3, [r1, r2]  0x5C8B
    std::vector<uint16_t> code = {0x5488, 0x5C8B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldstrb_reg_offset", "mem", bus.read32(0x1004), 0x78);
    check_eq_u32("ldstrb_reg_offset", "r3", cpu.R[3], 0x78);
}

// ────────────────────────────────────────────────────────────────────
// fmt 8 — sign/halfword with register offset
// ────────────────────────────────────────────────────────────────────

void test_ldstrh_reg_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678;
    cpu.R[1] = 0x1000;
    cpu.R[2] = 4;
    // STRH r0, [r1, r2]  0x5288 ; LDRH r3, [r1, r2]  0x5A8B
    std::vector<uint16_t> code = {0x5288, 0x5A8B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldstrh_reg_offset", "mem", bus.read32(0x1004), 0x5678);
    check_eq_u32("ldstrh_reg_offset", "r3", cpu.R[3], 0x5678);
}

void test_ldrsb_reg_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    cpu.R[2] = 4;
    bus.write16(0x1004, 0x0080u);   // byte 0x80 → sign-extend
    // LDRSB r3, [r1, r2]  0x568B
    std::vector<uint16_t> code = {0x568B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldrsb_reg_offset", "r3", cpu.R[3], 0xFFFFFF80u);
}

void test_ldrsh_reg_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[1] = 0x1000;
    cpu.R[2] = 4;
    bus.write16(0x1004, 0x8000u);   // bit 15 set → sign-extend
    // LDRSH r3, [r1, r2]  0x5E8B
    std::vector<uint16_t> code = {0x5E8B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldrsh_reg_offset", "r3", cpu.R[3], 0xFFFF8000u);
}

// ────────────────────────────────────────────────────────────────────
// fmt 9 — LDR/STR immediate offset
// ────────────────────────────────────────────────────────────────────

void test_ldstr_imm_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678;
    cpu.R[1] = 0x1000;
    // STR r0, [r1, #4]  0x6048 ; LDR r3, [r1, #4]  0x684B
    std::vector<uint16_t> code = {0x6048, 0x684B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldstr_imm_offset", "mem", bus.read32(0x1004), 0x12345678);
    check_eq_u32("ldstr_imm_offset", "r3", cpu.R[3], 0x12345678);
}

void test_ldstrb_imm_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678;
    cpu.R[1] = 0x1000;
    // STRB r0, [r1, #2]  0x7088 ; LDRB r3, [r1, #2]  0x788B
    std::vector<uint16_t> code = {0x7088, 0x788B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldstrb_imm_offset", "mem", bus.read32(0x1002), 0x78);
    check_eq_u32("ldstrb_imm_offset", "r3", cpu.R[3], 0x78);
}

// ────────────────────────────────────────────────────────────────────
// fmt 10 — LDRH/STRH immediate offset
// ────────────────────────────────────────────────────────────────────

void test_ldstrh_imm_offset() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x12345678;
    cpu.R[1] = 0x1000;
    // STRH r0, [r1, #2]  0x8048 ; LDRH r3, [r1, #2]  0x884B
    std::vector<uint16_t> code = {0x8048, 0x884B};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldstrh_imm_offset", "mem", bus.read32(0x1002), 0x5678);
    check_eq_u32("ldstrh_imm_offset", "r3", cpu.R[3], 0x5678);
}

// ────────────────────────────────────────────────────────────────────
// fmt 11 — SP-relative LDR/STR
// ────────────────────────────────────────────────────────────────────

void test_sp_rel_ldstr() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[13] = 0x2000;
    cpu.R[0] = 0xCAFE;
    // STR r0, [SP, #4]  0x9001 ; LDR r3, [SP, #4]  0x9B01
    std::vector<uint16_t> code = {0x9001, 0x9B01};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("sp_rel_ldstr", "mem", bus.read32(0x2004), 0xCAFE);
    check_eq_u32("sp_rel_ldstr", "r3", cpu.R[3], 0xCAFE);
}

// ────────────────────────────────────────────────────────────────────
// fmt 12 — ADD Rd, PC|SP, #imm
// ────────────────────────────────────────────────────────────────────

void test_add_pc_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // ADD r0, PC, #4 at 0x100: (0x100 + 4) & ~3 = 0x104, +4 → 0x108.
    std::vector<uint16_t> code = {0xA001};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("add_pc_imm", "r0", cpu.R[0], 0x108);
}

void test_add_sp_imm() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[13] = 0x2000;
    // ADD r0, SP, #4  0xA801
    std::vector<uint16_t> code = {0xA801};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("add_sp_imm", "r0", cpu.R[0], 0x2004);
}

// ────────────────────────────────────────────────────────────────────
// fmt 13 — ADD/SUB SP, #imm
// ────────────────────────────────────────────────────────────────────

void test_add_sub_sp() {
    // Splitting ADD/SUB into separate runs means a mis-decoded no-op
    // cannot round-trip back to the start value and silently pass.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[13] = 0x2000;
    // ADD SP, #16  0xB004
    std::vector<uint16_t> code = {0xB004};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("add_sp_imm", "sp", cpu.R[13], 0x2010);

    auto cpu2 = make_cpu();
    FlatBus bus2(64 * 1024);
    cpu2.R[13] = 0x2000;
    // SUB SP, #16  0xB084
    std::vector<uint16_t> code2 = {0xB084};
    run_thumb(cpu2, bus2, 0x100, code2, 8);
    check_eq_u32("sub_sp_imm", "sp", cpu2.R[13], 0x1FF0);
}

// ────────────────────────────────────────────────────────────────────
// fmt 14 — PUSH/POP
// ────────────────────────────────────────────────────────────────────

void test_push_pop() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[13] = 0x2000;
    cpu.R[0] = 0x11;
    cpu.R[1] = 0x22;
    cpu.R[2] = 0x33;
    cpu.R[3] = 0x44;
    // PUSH {r0-r3}  0xB40F ; POP {r0-r3}  0xBC0F
    std::vector<uint16_t> code = {0xB40F, 0xBC0F};
    run_thumb(cpu, bus, 0x100, code, 8);
    // After PUSH: SP = 0x1FF0, r0..r3 at 0x1FF0..0x1FFC. Asserting all
    // four slots pins the full layout (an offset-by-one store/load bug
    // would slip through a round-trip check that only inspects the ends).
    check_eq_u32("push_pop", "mem_r0", bus.read32(0x1FF0), 0x11);
    check_eq_u32("push_pop", "mem_r1", bus.read32(0x1FF4), 0x22);
    check_eq_u32("push_pop", "mem_r2", bus.read32(0x1FF8), 0x33);
    check_eq_u32("push_pop", "mem_r3", bus.read32(0x1FFC), 0x44);
    // POP restores the registers and the SP in ascending order.
    check_eq_u32("push_pop", "sp", cpu.R[13], 0x2000);
    check_eq_u32("push_pop", "r0", cpu.R[0], 0x11);
    check_eq_u32("push_pop", "r1", cpu.R[1], 0x22);
    check_eq_u32("push_pop", "r3", cpu.R[3], 0x44);
}

// ────────────────────────────────────────────────────────────────────
// fmt 15 — LDMIA/STMIA
// ────────────────────────────────────────────────────────────────────

void test_ldmia_stmia() {
    // STMIA path: stores and writeback.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    cpu.R[0] = 0x1000;
    cpu.R[1] = 0xAA;
    cpu.R[2] = 0xBB;
    // STMIA r0!, {r1, r2}  0xC006
    std::vector<uint16_t> code = {0xC006};
    run_thumb(cpu, bus, 0x100, code, 8);
    check_eq_u32("ldmia_stmia", "mem0", bus.read32(0x1000), 0xAA);
    check_eq_u32("ldmia_stmia", "mem1", bus.read32(0x1004), 0xBB);
    check_eq_u32("ldmia_stmia", "r0 after stm", cpu.R[0], 0x1008);

    // LDMIA path: loads and writeback from a fresh base.
    auto cpu2 = make_cpu();
    FlatBus bus2(64 * 1024);
    cpu2.R[0] = 0x1000;
    bus2.write32(0x1000, 0xAA);
    bus2.write32(0x1004, 0xBB);
    // LDMIA r0!, {r3, r4}  0xC818
    std::vector<uint16_t> code2 = {0xC818};
    run_thumb(cpu2, bus2, 0x100, code2, 8);
    check_eq_u32("ldmia_stmia", "r3", cpu2.R[3], 0xAA);
    check_eq_u32("ldmia_stmia", "r4", cpu2.R[4], 0xBB);
    check_eq_u32("ldmia_stmia", "r0 after ldm", cpu2.R[0], 0x1008);
}

// ────────────────────────────────────────────────────────────────────
// fmt 16 — conditional branch
// ────────────────────────────────────────────────────────────────────

void test_cond_branch_taken_and_fallthrough() {
    // Taken path: BEQ.
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOV r0, #1 ; CMP r0, #1 ; BEQ +2 ; MOV r0, #2 ; MOV r1, #9
    // BEQ at 0x104: target = 0x104 + 4 + (1<<1) = 0x10A → skips 0x106/0x108.
    std::vector<uint16_t> code = {0x2001, 0x2801, 0xD001, 0x2002, 0x2003, 0x2109};
    run_thumb(cpu, bus, 0x100, code, 16);
    check_eq_u32("cond_branch_taken", "r0", cpu.R[0], 1);
    check_eq_u32("cond_branch_taken", "r1", cpu.R[1], 9);

    // Fall-through path: BNE not taken.
    auto cpu2 = make_cpu();
    FlatBus bus2(64 * 1024);
    std::vector<uint16_t> code2 = {0x2001, 0x2801, 0xD101, 0x2002, 0x2109};
    run_thumb(cpu2, bus2, 0x100, code2, 16);
    check_eq_u32("cond_branch_fallthrough", "r0", cpu2.R[0], 2);
    check_eq_u32("cond_branch_fallthrough", "r1", cpu2.R[1], 9);
}

// ────────────────────────────────────────────────────────────────────
// fmt 17 — SWI
// ────────────────────────────────────────────────────────────────────

void test_swi() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    std::vector<uint16_t> code = {0xDFAB};   // SWI #0xAB
    auto result = run_thumb(cpu, bus, 0x100, code, 8);
    check_bool("swi", "returns Swi",
               result == armv4t::Interpreter::Result::Swi, true);
    // The interpreter signals Swi without advancing PC; the caller
    // (runtime exception entry) computes the return address.
    check_eq_u32("swi", "pc stays at instruction", cpu.R[15], 0x100);
}

// ────────────────────────────────────────────────────────────────────
// fmt 18 — unconditional branch
// ────────────────────────────────────────────────────────────────────

void test_uncond_branch() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // MOV r0, #1 ; B +2 ; MOV r0, #2 ; MOV r1, #9
    // B at 0x102: target = 0x102 + 4 + 2 = 0x108 → skips 0x104/0x106.
    std::vector<uint16_t> code = {0x2001, 0xE001, 0x2002, 0x2003, 0x2109};
    run_thumb(cpu, bus, 0x100, code, 16);
    check_eq_u32("uncond_branch", "r0", cpu.R[0], 1);
    check_eq_u32("uncond_branch", "r1", cpu.R[1], 9);
}

// ────────────────────────────────────────────────────────────────────
// fmt 19 — BL pair
// ────────────────────────────────────────────────────────────────────

void test_bl_pair() {
    auto cpu = make_cpu();
    FlatBus bus(64 * 1024);
    // BL at 0x100: upper 0xF000 (partial = 0x100+4+0 = 0x104),
    //              lower 0xF802 (imm11=2 → target = 0x104 + 4 = 0x108,
    //                             LR = (0x102+2)|1 = 0x105).
    // Landing: MOV r0, #7 at 0x108.
    std::vector<uint16_t> code = {0xF000, 0xF802, 0x2000, 0x2000, 0x2007};
    run_thumb(cpu, bus, 0x100, code, 16);
    check_eq_u32("bl_pair", "r0", cpu.R[0], 7);
    check_eq_u32("bl_pair", "lr", cpu.R[14], 0x105);
    check_bool("bl_pair", "T stays set", cpu.cpsr.t, true);
}

// Decoder-level checks for the BL pair halves (branch_target / swi_imm).
void test_bl_pair_decode_fields() {
    auto upper = armv4t::ThumbDecoder::decode(0xF000, 0x100);
    check_bool("bl_decode", "upper is BL_prefix",
               upper.op == armv4t::IrOp::BL_prefix, true);
    check_bool("bl_decode", "upper is branch+link",
               upper.is_branch && upper.branch_link, true);
    check_eq_u32("bl_decode", "upper partial target", upper.branch_target, 0x104);

    auto lower = armv4t::ThumbDecoder::decode(0xF802, 0x102);
    check_bool("bl_decode", "lower is BL_suffix",
               lower.op == armv4t::IrOp::BL_suffix, true);
    check_eq_u32("bl_decode", "lower swi_imm", lower.swi_imm, 4);
}

// Decoder-level checks for PC-relative addressing fields.
void test_pc_rel_decode_fields() {
    auto insn = armv4t::ThumbDecoder::decode(0x4801, 0x100);
    check_bool("pc_rel_decode", "is LDR", insn.op == armv4t::IrOp::LDR, true);
    check_bool("pc_rel_decode", "base register is PC", insn.mem.rn == 15, true);
    check_eq_u32("pc_rel_decode", "imm offset", insn.mem.imm_offset, 4);
    check_bool("pc_rel_decode", "pre-indexed add", insn.mem.add, true);
}

}  // namespace

int main() {
    test_lsl_imm();
    test_lsr_imm();
    test_asr_imm_sign_extends();
    test_add_sub_register();
    test_add_sub_imm3();
    test_alu_imm8();
    test_alu_reg_and();
    test_alu_reg_shift_by_register();
    test_alu_reg_neg();
    test_alu_reg_mul();
    test_alu_reg_adc_sbc();
    test_alu_reg_mvn();
    test_hi_reg_add_mov();
    test_bx_thumb_keeps_thumb_state();
    test_bx_lr();
    test_pc_rel_ldr();
    test_ldstr_reg_offset();
    test_ldstrb_reg_offset();
    test_ldstrh_reg_offset();
    test_ldrsb_reg_offset();
    test_ldrsh_reg_offset();
    test_ldstr_imm_offset();
    test_ldstrb_imm_offset();
    test_ldstrh_imm_offset();
    test_sp_rel_ldstr();
    test_add_pc_imm();
    test_add_sp_imm();
    test_add_sub_sp();
    test_push_pop();
    test_ldmia_stmia();
    test_cond_branch_taken_and_fallthrough();
    test_swi();
    test_uncond_branch();
    test_bl_pair();
    test_bl_pair_decode_fields();
    test_pc_rel_decode_fields();

    if (failures) {
        std::printf("\nthumb_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("thumb_tests: all checks passed\n");
    return 0;
}
