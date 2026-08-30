// a11y_source_rules.h — game-owned source-text observation metadata.
#pragma once

#include <cstddef>
#include <cstdint>

namespace gbarecomp {

enum class A11yPointerMode : std::uint8_t {
    Direct,
    Indirect,
    Both,
};

enum class A11yTextEncoding : std::uint8_t {
    Latin1,
    // Kingdom Hearts: Chain of Memories' European text stream. Printable
    // bytes are mostly Latin-1/Windows-1252, with low control bytes embedded
    // for line/page flow.
    KhComEuropean,
};

struct A11ySourceRule {
    std::uint32_t pc = 0;
    std::uint8_t reg = 0;
    A11yPointerMode pointer_mode = A11yPointerMode::Both;
    A11yTextEncoding encoding = A11yTextEncoding::Latin1;
};

// Exact, game-owned menu-focus observation. The rule is evaluated only when
// the configured translated guest function executes, so a RAM address reused
// by a different scene cannot accidentally produce speech. `base_reg +
// offset` identifies the guest field that owns the current selection. Values
// map to `labels[value - first_value]` and are announced only when they change
// (or when the function reappears after `inactive_frames`).
//
// This is an output-side accessibility observer: it performs host-only reads
// of the real guest state and never writes memory, KEYINPUT, timing or PPU
// state.
enum class A11yFocusAddressMode : std::uint8_t {
    // Read the field at g_cpu.R[base_reg] + offset. This is the preferred
    // shape for scene-owned objects whose storage can be recycled.
    RegisterRelative,
    // Read a verified global field at absolute_address. The exact callback PC
    // remains mandatory, so the address is never interpreted outside its
    // owning menu/update function.
    Absolute,
    // Read a guest pointer at g_cpu.R[base_reg] + offset, then read the focus
    // value at pointer + indirect_offset. This covers menus whose callback
    // owns a scene object but stores the live cursor in a separately allocated
    // child structure. Both reads remain callback-gated and read-only.
    RegisterIndirect,
};

enum class A11yFocusGuardMode : std::uint8_t {
    // Use guard_address when it is non-zero. A zero address means that the
    // rule has no activity guard, preserving the original rule behaviour.
    Absolute,
    // Read the guard from g_cpu.R[base_reg] + guard_offset. This is useful for
    // scene-owned state machines where the same object also owns the cursor.
    RegisterRelative,
};

// Optional semantic value paired with a focus item. Enabling it (width 1, 2
// or 4) means the spoken focus announcement is extended with a verified
// numeric field that the same callback owns — for example a card name plus its
// remaining count, or a deck slot plus its size. The value follows the focus
// rule's own address mode and is read with the same callback gate and activity
// guard, so both fields share one exact-owner invariant:
//
//   RegisterRelative:  g_cpu.R[base_reg] + offset
//   RegisterIndirect:  pointer (loaded from base_reg + focus offset)
//                      + indirect_offset
//   Absolute:          absolute_address
//
// The value is announced only when it passes the reviewed [min, max] range. A
// transient, unreadable or out-of-range value is omitted rather than guessed
// and never blocks the focus label itself. Because the read happens at the
// same callback entry as the focus, the existing same-frame coalescing keeps
// transient internal assignments silent.
struct A11yFocusValue {
    std::int32_t offset = 0;              // RegisterRelative field
    std::int32_t indirect_offset = 0;     // RegisterIndirect field
    std::uint32_t absolute_address = 0;   // Absolute field
    std::uint8_t width = 0;               // 1/2/4 enables; 0 disables
    std::uint32_t min = 0;
    std::uint32_t max = 0xFFFFFFFFu;
    const char* prefix = nullptr;         // e.g. ", " before the number
    const char* suffix = nullptr;         // e.g. " remaining"
};

struct A11yFocusRule {
    std::uint32_t pc = 0;
    std::uint8_t base_reg = 0;
    std::int32_t offset = 0;
    std::uint8_t width = 1;  // 1, 2 or 4 bytes, little-endian
    std::uint32_t first_value = 0;
    const char* const* labels = nullptr;
    std::size_t label_count = 0;
    const char* prefix = nullptr;
    const char* suffix = nullptr;
    std::uint32_t inactive_frames = 30;
    bool announce_initial = true;
    A11yFocusAddressMode address_mode =
        A11yFocusAddressMode::RegisterRelative;
    std::uint32_t absolute_address = 0;
    // Optional absolute scene/activity guard. When non-zero, the focus field
    // is valid only while (guard & guard_mask) == (guard_value & guard_mask).
    // This prevents a reused callback/global from speaking during boot or a
    // different scene.
    std::uint32_t guard_address = 0;
    std::uint8_t guard_width = 1;
    std::uint32_t guard_mask = 0xFFFFFFFFu;
    std::uint32_t guard_value = 0;
    // RegisterIndirect-only displacement applied after loading the pointer at
    // base_reg + offset. Appended for aggregate-initializer compatibility with
    // existing game rules.
    std::int32_t indirect_offset = 0;
    // Optional register-relative guard. Absolute remains the default so all
    // existing rules retain their exact semantics.
    A11yFocusGuardMode guard_mode = A11yFocusGuardMode::Absolute;
    std::int32_t guard_offset = 0;
    // Optional paired semantic value announced together with the focus label.
    // Appended last so existing aggregate-initialized rules keep compiling;
    // the default member initializer keeps -Wmissing-field-initializers quiet
    // for rules that do not use a pairing.
    A11yFocusValue value{};
};

// Exact, game-owned scene/prompt announcement. Some interactive screens do not
// expose a changing selection value: a title prompt such as "Press Start" is
// present or absent. A presence rule is therefore keyed only by the translated
// guest callback that owns the visible scene, plus an optional RAM guard. It
// announces once on entry and remains silent while that callback continues to
// execute every frame.
//
// As with focus rules, this is a read-only host observer. It never writes guest
// memory, KEYINPUT, timing, or display state.
struct A11yPresenceRule {
    std::uint32_t pc = 0;
    const char* text = nullptr;
    std::uint32_t inactive_frames = 30;
    bool announce_initial = true;
    std::uint32_t guard_address = 0;
    std::uint8_t guard_width = 1;
    std::uint32_t guard_mask = 0xFFFFFFFFu;
    std::uint32_t guard_value = 0;
};

}  // namespace gbarecomp
