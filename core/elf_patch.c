/* elf_patch.c -- see elf_patch.h and patch/patch_gonkulator.py. */
#include "elf_patch.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PT_LOAD 1u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
#define PROCESS_SLOT 8u
#define VADDR_BASE 0x8000u
#define TRAMP_CODE_LEN 28u
#define PHDR_OFF_FILESZ 16u
#define PHDR_OFF_MEMSZ 20u

typedef struct
{
  uint32_t p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align;
} Phdr;

static uint32_t rd32(const uint8_t* d, size_t off)
{
  return (uint32_t)d[off] | ((uint32_t)d[off + 1] << 8) | ((uint32_t)d[off + 2] << 16)
         | ((uint32_t)d[off + 3] << 24);
}

static uint16_t rd16(const uint8_t* d, size_t off)
{
  return (uint16_t)(d[off] | (d[off + 1] << 8));
}

static void wr32(uint8_t* d, size_t off, uint32_t v)
{
  d[off] = (uint8_t)v;
  d[off + 1] = (uint8_t)(v >> 8);
  d[off + 2] = (uint8_t)(v >> 16);
  d[off + 3] = (uint8_t)(v >> 24);
}

static void set_err(char* err, size_t err_size, const char* fmt, ...)
{
  if (!err || err_size == 0)
    return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, err_size, fmt, ap);
  va_end(ap);
}

typedef struct
{
  uint32_t cave_off;
  uint32_t cave_vaddr;
  uint32_t bss_vaddr;
} ElfCaveAlloc;

/* Shared ELF32 ARM phdr parser and inter-segment code-cave / BSS slot allocator.
 * Reserves `code_len` bytes from the verified-zero gap immediately after the
 * single R+E PT_LOAD segment and `bss_bytes` bytes at the end of the single R+W
 * PT_LOAD segment's p_memsz. Updates the ELF headers only after all checks pass. */
static bool elf_reserve_cave_and_bss(uint8_t* data, size_t data_len, uint32_t code_len, uint32_t bss_bytes,
                                      ElfCaveAlloc* out_alloc, char* err, size_t err_size)
{
  if (data_len < 52)
  {
    set_err(err, err_size, "file too small to be an ELF binary");
    return false;
  }
  if (memcmp(data, "\x7f"
                    "ELF",
             4)
      != 0)
  {
    set_err(err, err_size, "not an ELF file");
    return false;
  }
  if (data[4] != 1)
  {
    set_err(err, err_size, "not a 32-bit ELF");
    return false;
  }
  if (data[5] != 1)
  {
    set_err(err, err_size, "not a little-endian ELF");
    return false;
  }

  uint16_t e_type = rd16(data, 16);
  uint16_t e_machine = rd16(data, 18);
  uint32_t e_phoff = rd32(data, 28);
  uint16_t e_phentsize = rd16(data, 42);
  uint16_t e_phnum = rd16(data, 44);

  if (e_machine != 40)
  {
    set_err(err, err_size, "not ARM (EM_ARM=40), got e_machine=%u", (unsigned)e_machine);
    return false;
  }
  if (e_type != 2)
  {
    set_err(err, err_size, "expected ET_EXEC (non-PIE), got e_type=%u", (unsigned)e_type);
    return false;
  }
  if ((size_t)e_phoff + (size_t)e_phentsize * e_phnum > data_len)
  {
    set_err(err, err_size, "program header table out of bounds");
    return false;
  }

  Phdr* phdrs = (Phdr*)malloc(sizeof(Phdr) * e_phnum);
  if (!phdrs)
  {
    set_err(err, err_size, "out of memory");
    return false;
  }
  for (uint16_t i = 0; i < e_phnum; ++i)
  {
    size_t off = (size_t)e_phoff + (size_t)i * e_phentsize;
    phdrs[i].p_type = rd32(data, off);
    phdrs[i].p_offset = rd32(data, off + 4);
    phdrs[i].p_vaddr = rd32(data, off + 8);
    phdrs[i].p_paddr = rd32(data, off + 12);
    phdrs[i].p_filesz = rd32(data, off + 16);
    phdrs[i].p_memsz = rd32(data, off + 20);
    phdrs[i].p_flags = rd32(data, off + 24);
    phdrs[i].p_align = rd32(data, off + 28);
  }

  int code_idx = -1, data_idx = -1, code_count = 0, data_count = 0;
  for (uint16_t i = 0; i < e_phnum; ++i)
  {
    if (phdrs[i].p_type != PT_LOAD)
      continue;
    if (phdrs[i].p_flags == (PF_R | PF_X))
    {
      code_idx = i;
      code_count++;
    }
    else if (phdrs[i].p_flags == (PF_R | PF_W))
    {
      data_idx = i;
      data_count++;
    }
  }
  if (code_count != 1 || data_count != 1)
  {
    set_err(err, err_size,
            "REFUSING: expected exactly one plain R+E LOAD segment and one plain R+W LOAD segment, found %d and %d "
            "-- binary layout changed, re-verify before proceeding.",
            code_count, data_count);
    free(phdrs);
    return false;
  }

  Phdr* code_seg = &phdrs[code_idx];
  Phdr* data_seg = &phdrs[data_idx];
  uint32_t code_file_end = code_seg->p_offset + code_seg->p_filesz;

  int next_idx = -1;
  for (uint16_t i = 0; i < e_phnum; ++i)
  {
    if (phdrs[i].p_type != PT_LOAD || (int)i == code_idx)
      continue;
    if (phdrs[i].p_offset < code_file_end)
      continue;
    if (next_idx == -1 || phdrs[i].p_offset < phdrs[next_idx].p_offset)
      next_idx = i;
  }
  if (next_idx == -1)
  {
    set_err(err, err_size,
            "REFUSING: no later PT_LOAD segment found to bound the code cave -- binary layout "
            "changed, re-verify before proceeding.");
    free(phdrs);
    return false;
  }

  uint32_t gap_size = phdrs[next_idx].p_offset - code_file_end;
  if (gap_size < code_len || (size_t)code_file_end + code_len > data_len)
  {
    set_err(err, err_size,
            "REFUSING: no verified-zero, currently-unmapped-by-any-segment gap of >= %u bytes found right after "
            "the R+E segment's file end -- binary layout changed, re-verify before proceeding.",
            code_len);
    free(phdrs);
    return false;
  }
  for (uint32_t i = 0; i < gap_size; ++i)
  {
    if (data[code_file_end + i] != 0)
    {
      set_err(err, err_size,
              "REFUSING: inter-segment gap is not genuinely dead space (non-zero byte at offset "
              "0x%x) -- binary layout changed, re-verify before proceeding.",
              (unsigned)(code_file_end + i));
      free(phdrs);
      return false;
    }
  }

  out_alloc->cave_off = code_file_end;
  out_alloc->cave_vaddr = code_seg->p_vaddr + code_seg->p_filesz;
  out_alloc->bss_vaddr = data_seg->p_vaddr + data_seg->p_memsz;

  size_t code_phdr_base = (size_t)e_phoff + (size_t)code_idx * e_phentsize;
  wr32(data, code_phdr_base + PHDR_OFF_FILESZ, code_seg->p_filesz + code_len);
  wr32(data, code_phdr_base + PHDR_OFF_MEMSZ, code_seg->p_memsz + code_len);

  size_t data_phdr_memsz_off = (size_t)e_phoff + (size_t)data_idx * e_phentsize + PHDR_OFF_MEMSZ;
  wr32(data, data_phdr_memsz_off, data_seg->p_memsz + bss_bytes);

  free(phdrs);
  return true;
}

bool nam_elf_patch_gonkulator(uint8_t* data, size_t data_len, const uint8_t tramp_in[32], uint32_t engine_vtable,
                               uint32_t orig_fn, uint32_t slot_idx, ElfPatchResult* result, char* err, size_t err_size)
{
  uint32_t slot = slot_idx ? slot_idx : PROCESS_SLOT;
  uint32_t slot_vaddr = engine_vtable + slot * 4;
  uint32_t slot_file_offset = slot_vaddr - VADDR_BASE;
  if (data_len < 52 || (size_t)slot_file_offset + 4 > data_len)
  {
    set_err(err, err_size, "vtable slot file offset out of bounds");
    return false;
  }

  uint32_t orig_val = rd32(data, slot_file_offset);
  if (orig_val != orig_fn)
  {
    set_err(err, err_size,
            "REFUSING: AnxietyOD vtable slot @ 0x%x holds 0x%x, expected 0x%x -- wrong binary / wrong --model / "
            "already patched / stale offsets -- re-verify before proceeding.",
            (unsigned)slot_file_offset, (unsigned)orig_val, (unsigned)orig_fn);
    return false;
  }

  ElfCaveAlloc alloc;
  if (!elf_reserve_cave_and_bss(data, data_len, TRAMP_CODE_LEN, 4u, &alloc, err, err_size))
    return false;

  uint8_t tramp[32];
  memcpy(tramp, tramp_in, 32);
  wr32(tramp, 20, alloc.bss_vaddr);
  wr32(tramp, 24, orig_fn);

  memcpy(data + alloc.cave_off, tramp, TRAMP_CODE_LEN);
  wr32(data, slot_file_offset, alloc.cave_vaddr);

  result->hook_slot_addr = alloc.bss_vaddr;
  result->trampoline_vaddr = alloc.cave_vaddr;
  return true;
}

static uint32_t encode_movw_ip(uint32_t addr)
{
  uint32_t lo = addr & 0xffffu;
  return 0xe300c000u | ((lo & 0xf000u) << 4) | (lo & 0x0fffu);
}

static uint32_t encode_movt_ip(uint32_t addr)
{
  uint32_t hi = (addr >> 16) & 0xffffu;
  return 0xe340c000u | ((hi & 0xf000u) << 4) | (hi & 0x0fffu);
}

bool nam_elf_patch_amp_ui(uint8_t* data, size_t data_len, const uint8_t* stub_bin, size_t stub_len,
                          AmpUiPatchResult* result, char* err, size_t err_size)
{
  static const uint32_t kDescSitesVa[2] = {0x3ece34u, 0x3ed2f0u};
  static const uint32_t kDescExpected[5] = {0xe3a02f5bu, 0xe30f309cu, 0xe3403315u, 0xe28d1f4eu, 0xe0223592u};
  static const uint32_t kTagSitesVa[2] = {0x3ece98u, 0x3ed354u};
  static const uint32_t kTagExpected[3] = {0xe30b3990u, 0xe3403181u, 0xe7931105u};
  static const uint32_t kBlxIp = 0xe12fff3cu;
  static const uint32_t kAddR1Sp312 = 0xe28d1f4eu;
  static const uint32_t kArmNop = 0xe1a00000u;

  if (!stub_bin || stub_len < 16u || (stub_len & 3u) != 0u || stub_len > 1024u)
  {
    set_err(err, err_size, "invalid UI trampoline stub length (%zu)", stub_len);
    return false;
  }

  for (size_t s = 0; s < 2; ++s)
  {
    uint32_t fo = kDescSitesVa[s] - VADDR_BASE;
    if ((size_t)fo + 20u > data_len)
    {
      set_err(err, err_size, "UI desc site 0x%x out of bounds", kDescSitesVa[s]);
      return false;
    }
    for (size_t w = 0; w < 5; ++w)
    {
      uint32_t got = rd32(data, (size_t)fo + w * 4u);
      if (got != kDescExpected[w])
      {
        set_err(err, err_size, "REFUSING: UI desc site @ 0x%x word %zu holds 0x%08x, expected 0x%08x",
                kDescSitesVa[s], w, got, kDescExpected[w]);
        return false;
      }
    }
  }

  for (size_t s = 0; s < 2; ++s)
  {
    uint32_t fo = kTagSitesVa[s] - VADDR_BASE;
    if ((size_t)fo + 12u > data_len)
    {
      set_err(err, err_size, "UI tag site 0x%x out of bounds", kTagSitesVa[s]);
      return false;
    }
    for (size_t w = 0; w < 3; ++w)
    {
      uint32_t got = rd32(data, (size_t)fo + w * 4u);
      if (got != kTagExpected[w])
      {
        set_err(err, err_size, "REFUSING: UI tag site @ 0x%x word %zu holds 0x%08x, expected 0x%08x",
                kTagSitesVa[s], w, got, kTagExpected[w]);
        return false;
      }
    }
  }

  ElfCaveAlloc alloc;
  if (!elf_reserve_cave_and_bss(data, data_len, (uint32_t)stub_len, 8u, &alloc, err, err_size))
    return false;

  uint32_t desc_slot = alloc.bss_vaddr;
  uint32_t tag_slot = alloc.bss_vaddr + 4u;
  uint32_t desc_entry = alloc.cave_vaddr + 0x00u;
  uint32_t tag_entry = alloc.cave_vaddr + 0x04u;

  memcpy(data + alloc.cave_off, stub_bin, stub_len);
  wr32(data, (size_t)alloc.cave_off + 0x08u, desc_slot);
  wr32(data, (size_t)alloc.cave_off + 0x0cu, tag_slot);

  uint32_t desc_patch[5] = {
      encode_movw_ip(desc_entry),
      encode_movt_ip(desc_entry),
      kBlxIp,
      kAddR1Sp312,
      kArmNop,
  };
  for (size_t s = 0; s < 2; ++s)
  {
    uint32_t fo = kDescSitesVa[s] - VADDR_BASE;
    for (size_t w = 0; w < 5; ++w)
      wr32(data, (size_t)fo + w * 4u, desc_patch[w]);
  }

  uint32_t tag_patch[3] = {
      encode_movw_ip(tag_entry),
      encode_movt_ip(tag_entry),
      kBlxIp,
  };
  for (size_t s = 0; s < 2; ++s)
  {
    uint32_t fo = kTagSitesVa[s] - VADDR_BASE;
    for (size_t w = 0; w < 3; ++w)
      wr32(data, (size_t)fo + w * 4u, tag_patch[w]);
  }

  result->ui_desc_slot_addr = desc_slot;
  result->ui_tag_slot_addr = tag_slot;
  result->stub_vaddr = alloc.cave_vaddr;
  return true;
}

typedef struct
{
  uint32_t va;
  uint32_t veneer_off;
  uint32_t words;
  bool use_blx;
  uint32_t expected[4];
} WakeDetourSpec;

typedef struct
{
  uint32_t va;
  uint32_t expected;
  uint32_t replacement;
} WakeWordPatchSpec;

static bool verify_and_read_wake_vtable(const uint8_t* data, size_t data_len, uint32_t vt_va, uint32_t total_words,
                                        uint32_t slot_idx, uint32_t expected_slot, uint32_t* out_start_fo, char* err,
                                        size_t err_size)
{
  /* Itanium ABI virtual-base class vtables carry a 9-word (36-byte) negative prefix
   * [-9..-1] (vbase_offset at -36, top_offset at -8, RTTI typeinfo* at -4). */
  static const uint32_t kWakeVtPrefixBytes = 36u;
  if (vt_va < VADDR_BASE + kWakeVtPrefixBytes)
  {
    set_err(err, err_size, "REFUSING: Wake Chorus vtable VA 0x%x below ELF base", vt_va);
    return false;
  }
  uint32_t start_fo = (vt_va - kWakeVtPrefixBytes) - VADDR_BASE;
  uint64_t byte_len = (uint64_t)total_words * 4u;
  if ((uint64_t)start_fo + byte_len > data_len)
  {
    set_err(err, err_size, "REFUSING: Wake Chorus vtable @ 0x%x out of bounds", vt_va);
    return false;
  }
  uint32_t got = rd32(data, (size_t)start_fo + kWakeVtPrefixBytes + (size_t)slot_idx * 4u);
  if (got != expected_slot)
  {
    set_err(err, err_size, "REFUSING: Wake Chorus vtable @ 0x%x slot[%u] holds 0x%08x, expected 0x%08x", vt_va,
            slot_idx, got, expected_slot);
    return false;
  }
  *out_start_fo = start_fo;
  return true;
}

bool nam_elf_patch_wake_chorus(uint8_t* data, size_t data_len, const uint8_t* stub_bin, size_t stub_len,
                               WakeChorusPatchResult* result, char* err, size_t err_size)
{
  if (!data || !stub_bin || !result)
  {
    set_err(err, err_size, "null arg to nam_elf_patch_wake_chorus");
    return false;
  }
  if (stub_len < 0x144u || (stub_len & 3u) != 0u || stub_len > 8192u)
  {
    set_err(err, err_size, "unexpected custom FX stub length %zu (expected 324..8192, 4-byte aligned)", stub_len);
    return false;
  }
  uint32_t str_rel = rd32(stub_bin, 0x7cu);
  bool is_veneer_mode = (str_rel == 0u);
  uint32_t rs_str_rel = rd32(stub_bin, 0xa8u);
  uint32_t st_str_rel = rd32(stub_bin, 0xecu);
  uint32_t d2_str_rel = rd32(stub_bin, 0x108u);
  uint32_t mb_str_rel = rd32(stub_bin, 0x124u);
  uint32_t hl_str_rel = rd32(stub_bin, 0x140u);
  if (!is_veneer_mode &&
      (str_rel < 0x144u || str_rel >= (uint32_t)stub_len || rs_str_rel < 0x144u || rs_str_rel >= (uint32_t)stub_len ||
       st_str_rel < 0x144u || st_str_rel >= (uint32_t)stub_len || d2_str_rel < 0x144u ||
       d2_str_rel >= (uint32_t)stub_len || mb_str_rel < 0x144u || mb_str_rel >= (uint32_t)stub_len ||
       hl_str_rel < 0x144u || hl_str_rel >= (uint32_t)stub_len))
  {
    set_err(err, err_size, "REFUSING: custom FX stub string offset out of bounds (len=%zu)", stub_len);
    return false;
  }

  static const uint32_t kWakeVtPrefixBytes = 36u;
  static const uint32_t kDspChorusVtWords = 38u; /* [-9..+28] = 152 B */
  static const uint32_t kEngChorusVtWords = 35u; /* [-9..+25] = 140 B */

  static const uint32_t kDspChorusVtVa = 0x017de434u;
  static const uint32_t kDspChorusSlot19Fn = 0x00289de8u;
  static const uint32_t kEngChorusVtVa = 0x017eba54u;
  static const uint32_t kEngChorusSlot8Fn = 0x002df3c0u;

  static const uint32_t kDspTapeVtVa = 0x017df634u;
  static const uint32_t kDspTapeSlot19Fn = 0x00294fd0u;
  static const uint32_t kEngTapeVtVa = 0x017eebecu;
  static const uint32_t kEngTapeSlot8Fn = 0x002e9558u;

  static const uint32_t kDspDynDelayVtVa = 0x017df364u;
  static const uint32_t kDspDynDelaySlot19Fn = 0x00292b48u;
  static const uint32_t kEngDynDelayVtVa = 0x017eeaf0u;
  static const uint32_t kEngDynDelaySlot8Fn = 0x002e5800u;

  static const uint32_t kDspBbdVtVa = 0x017df124u;
  static const uint32_t kDspBbdSlot19Fn = 0x002932e8u;
  static const uint32_t kEngBbdVtVa = 0x017ee9f0u;
  static const uint32_t kEngBbdSlot8Fn = 0x002e6438u;

  static const uint32_t kDspCompVtVa = 0x017df2d4u;
  static const uint32_t kDspCompSlot19Fn = 0x00297530u;
  static const uint32_t kEngCompVtVa = 0x017eea70u;
  static const uint32_t kEngCompSlot8Fn = 0x002eca60u;

  uint32_t dsp_vt_fo = 0u, eng_vt_fo = 0u;
  uint32_t st_dsp_vt_fo = 0u, st_eng_vt_fo = 0u;
  uint32_t d2_dsp_vt_fo = 0u, d2_eng_vt_fo = 0u;
  uint32_t mb_dsp_vt_fo = 0u, mb_eng_vt_fo = 0u;
  uint32_t hl_dsp_vt_fo = 0u, hl_eng_vt_fo = 0u;
  if (!verify_and_read_wake_vtable(data, data_len, kDspChorusVtVa, kDspChorusVtWords, 19u, kDspChorusSlot19Fn,
                                   &dsp_vt_fo, err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kEngChorusVtVa, kEngChorusVtWords, 8u, kEngChorusSlot8Fn, &eng_vt_fo,
                                   err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kDspTapeVtVa, kDspChorusVtWords, 19u, kDspTapeSlot19Fn,
                                   &st_dsp_vt_fo, err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kEngTapeVtVa, kEngChorusVtWords, 8u, kEngTapeSlot8Fn, &st_eng_vt_fo,
                                   err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kDspDynDelayVtVa, kDspChorusVtWords, 19u, kDspDynDelaySlot19Fn,
                                   &d2_dsp_vt_fo, err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kEngDynDelayVtVa, kEngChorusVtWords, 8u, kEngDynDelaySlot8Fn,
                                   &d2_eng_vt_fo, err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kDspBbdVtVa, kDspChorusVtWords, 19u, kDspBbdSlot19Fn, &mb_dsp_vt_fo,
                                   err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kEngBbdVtVa, kEngChorusVtWords, 8u, kEngBbdSlot8Fn, &mb_eng_vt_fo,
                                   err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kDspCompVtVa, kDspChorusVtWords, 19u, kDspCompSlot19Fn,
                                   &hl_dsp_vt_fo, err, err_size) ||
      !verify_and_read_wake_vtable(data, data_len, kEngCompVtVa, kEngChorusVtWords, 8u, kEngCompSlot8Fn, &hl_eng_vt_fo,
                                   err, err_size))
  {
    return false;
  }

  static const WakeDetourSpec kDetours[] = {
      {0x1e88acu, 0x08u, 3u, false, {0xe351005bu, 0x979ff101u, 0xea0006c1u, 0u}},
      {0x5d8cc4u, 0x0cu, 3u, false, {0xe51f3254u, 0xe1560003u, 0x0a000042u, 0u}},
      {0x5d8fb8u, 0x10u, 3u, true,  {0xe30f1488u, 0xe3401156u, 0xe28d00f8u, 0u}},
      {0x05a048u, 0x14u, 3u, true,  {0xe28d2074u, 0xe28d0f56u, 0xeb0042fbu, 0u}},
      {0x5bd9ecu, 0x18u, 3u, true,  {0xe1a00004u, 0xebfe8265u, 0xe59d0360u, 0u}},
      {0x5c354cu, 0x1cu, 3u, true,  {0xe28d2e36u, 0xe58d5000u, 0xebfe60dcu, 0u}},
      {0x5e8884u, 0x20u, 3u, false, {0xe28dd024u, 0xe1cd40d0u, 0xe1cd60d8u, 0u}},
      {0x07a0dcu, 0x24u, 4u, true,  {0xe3052448u, 0xe340215cu, 0xe1a00007u, 0xe7921103u}},
      {0x0a0cb4u, 0x28u, 3u, false, {0xe35300a6u, 0x9a000037u, 0xe3083610u, 0u}},
      {0x3b44e0u, 0x2cu, 3u, false, {0xe28aa001u, 0xe35a00a7u, 0x0a00018bu, 0u}},
      {0x3b4abcu, 0x30u, 3u, true,  {0xe3083fc8u, 0xe3403181u, 0xe793110au, 0u}},
      {0x3ec9c4u, 0x34u, 4u, true,  {0xe30b3fa8u, 0xe3403181u, 0xe28d1f4eu, 0xe7932107u}},
      {0x3ed6ecu, 0x34u, 4u, true,  {0xe30b3fa8u, 0xe3403181u, 0xe28d1f4eu, 0xe7932107u}},
      {0x3eca0cu, 0x38u, 3u, true,  {0xe30b3d08u, 0xe3403181u, 0xe7931107u, 0u}},
      {0x3ed734u, 0x38u, 3u, true,  {0xe30b3d08u, 0xe3403181u, 0xe7931107u, 0u}},
      {0x3ee7e4u, 0x3cu, 4u, true,  {0xe30b3a68u, 0xe3403181u, 0xe59d0050u, 0xe7931102u}},
      {0x3ef764u, 0x40u, 4u, true,  {0xe30b3a68u, 0xe3403181u, 0xe59d0060u, 0xe7931102u}},
      {0x3a5f30u, 0x44u, 3u, false, {0xe590255cu, 0xe1a03001u, 0xe52de004u, 0u}},
      {0x3aaa68u, 0x48u, 3u, false, {0xe35200a6u, 0xd3530000u, 0x0a000119u, 0u}},
      {0x3abd84u, 0x4cu, 3u, false, {0xe2463001u, 0xe35300a5u, 0x9a00000du, 0u}},
      {0x3b69d8u, 0x50u, 3u, false, {0xe2866001u, 0xe35600a8u, 0x0a000011u, 0u}},
      {0x3b69f8u, 0x54u, 3u, true,  {0xe3083d28u, 0xe3403181u, 0xe7932106u, 0u}},
      {0x3c2314u, 0x58u, 3u, false, {0xe2844001u, 0xe35400a8u, 0x0a000011u, 0u}},
      {0x3c2334u, 0x5cu, 3u, true,  {0xe3093418u, 0xe3403181u, 0xe7932104u, 0u}},
      {0x3a653cu, 0x80u, 4u, true,  {0xe3580000u, 0xe58d301cu, 0xe0843103u, 0xe593a154u}},
      {0x3d47b0u, 0x84u, 4u, false, {0xe2800004u, 0xe1cd40d0u, 0xe28dd018u, 0xea068fb0u}},
      {0x05a194u, 0xacu, 3u, true,  {0xe28d2068u, 0xe28d0f5fu, 0xeb0042a8u, 0u}},
      {0x059e7cu, 0xb0u, 3u, true,  {0xe28d2080u, 0xe28d0f4du, 0xeb00436eu, 0u}},
      {0x3d26ccu, 0x144u, 3u, true, {0xe2840008u, 0xe592701cu, 0xe7911105u, 0u}},
      {0x3d2720u, 0x148u, 3u, true, {0xe0845005u, 0xe3a03001u, 0xe5c53994u, 0u}},
  };
  static const WakeWordPatchSpec kBoundsPatches[] = {
      {0x3ed6c8u, 0xe35200a2u, 0xe35200adu},
      {0x3ee718u, 0xe35300a2u, 0xe35300adu},
      {0x3ef698u, 0xe35300a2u, 0xe35300adu},
  };

  for (size_t i = 0; i < sizeof(kDetours) / sizeof(kDetours[0]); ++i)
  {
    const WakeDetourSpec* s = &kDetours[i];
    if (s->va < VADDR_BASE)
    {
      set_err(err, err_size, "REFUSING: Wake Chorus site @ 0x%x below ELF base", s->va);
      return false;
    }
    uint32_t fo = s->va - VADDR_BASE;
    if ((uint64_t)fo + (uint64_t)s->words * 4u > data_len)
    {
      set_err(err, err_size, "REFUSING: Wake Chorus site @ 0x%x out of bounds", s->va);
      return false;
    }
    for (uint32_t w = 0; w < s->words; ++w)
    {
      uint32_t got = rd32(data, (size_t)fo + (size_t)w * 4u);
      if (got != s->expected[w])
      {
        set_err(err, err_size, "REFUSING: Wake Chorus site @ 0x%x word %u holds 0x%08x, expected 0x%08x", s->va, w, got,
                s->expected[w]);
        return false;
      }
    }
  }

  for (size_t i = 0; i < sizeof(kBoundsPatches) / sizeof(kBoundsPatches[0]); ++i)
  {
    const WakeWordPatchSpec* b = &kBoundsPatches[i];
    uint32_t fo = b->va - VADDR_BASE;
    if ((uint64_t)fo + 4u > data_len)
    {
      set_err(err, err_size, "REFUSING: Wake Chorus bounds @ 0x%x out of bounds", b->va);
      return false;
    }
    uint32_t got = rd32(data, fo);
    if (got != b->expected)
    {
      set_err(err, err_size, "REFUSING: Wake Chorus bounds @ 0x%x holds 0x%08x, expected 0x%08x", b->va, got,
              b->expected);
      return false;
    }
  }

  uint32_t dsp_vt_bytes = kDspChorusVtWords * 4u;
  uint32_t eng_vt_bytes = kEngChorusVtWords * 4u;
  uint32_t vt_pair_bytes = dsp_vt_bytes + eng_vt_bytes;
  uint32_t total_cave_bytes = (uint32_t)stub_len;
  ElfCaveAlloc alloc;
  /* Reserve 336 B (6 x 56 B custom FX blocks) + 1752 B (6 x 292 B self-cloned vtables in .bss):
   *   block k (0..5) at bss + 56*k:
   *     proc_slot = bss + 56*k (except Wake +4 holds shared ui_slot)
   *     dspmod_ptr_slot + 56*k = bss + 8 + 56*k:
   *       +0..+31  : 4x {owner_sl, mod_ptr}
   *       +32..+43 : proxy_vec
   *       +44..+47 : param_group_ptr
   *   vtables at bss + 336 + 292*k:
   *     +0..+151   : DSPModule vtable (38w, prefix 36 B -> vptr at +36)
   *     +152..+291 : Engine vtable (35w, prefix 36 B -> vptr at +188) */
  if (!elf_reserve_cave_and_bss(data, data_len, total_cave_bytes, 336u + 6u * vt_pair_bytes, &alloc, err, err_size))
    return false;

  uint32_t proc_slot = alloc.bss_vaddr;
  uint32_t ui_slot = alloc.bss_vaddr + 4u;
  uint32_t dspmod_ptr_slot = alloc.bss_vaddr + 8u;
  uint32_t rs_proc_slot = alloc.bss_vaddr + 56u;
  uint32_t st_proc_slot = alloc.bss_vaddr + 112u;
  uint32_t d2_proc_slot = alloc.bss_vaddr + 168u;
  uint32_t mb_proc_slot = alloc.bss_vaddr + 224u;
  uint32_t hl_proc_slot = alloc.bss_vaddr + 280u;

  uint32_t vt_bss_va = alloc.bss_vaddr + 336u;
  uint32_t dsp_vt_ptr_va = vt_bss_va + 0u * vt_pair_bytes + kWakeVtPrefixBytes;
  uint32_t eng_vt_ptr_va = vt_bss_va + 0u * vt_pair_bytes + dsp_vt_bytes + kWakeVtPrefixBytes;
  uint32_t rs_dsp_vt_ptr_va = vt_bss_va + 1u * vt_pair_bytes + kWakeVtPrefixBytes;
  uint32_t rs_eng_vt_ptr_va = vt_bss_va + 1u * vt_pair_bytes + dsp_vt_bytes + kWakeVtPrefixBytes;
  uint32_t st_dsp_vt_ptr_va = vt_bss_va + 2u * vt_pair_bytes + kWakeVtPrefixBytes;
  uint32_t st_eng_vt_ptr_va = vt_bss_va + 2u * vt_pair_bytes + dsp_vt_bytes + kWakeVtPrefixBytes;
  uint32_t d2_dsp_vt_ptr_va = vt_bss_va + 3u * vt_pair_bytes + kWakeVtPrefixBytes;
  uint32_t d2_eng_vt_ptr_va = vt_bss_va + 3u * vt_pair_bytes + dsp_vt_bytes + kWakeVtPrefixBytes;
  uint32_t mb_dsp_vt_ptr_va = vt_bss_va + 4u * vt_pair_bytes + kWakeVtPrefixBytes;
  uint32_t mb_eng_vt_ptr_va = vt_bss_va + 4u * vt_pair_bytes + dsp_vt_bytes + kWakeVtPrefixBytes;
  uint32_t hl_dsp_vt_ptr_va = vt_bss_va + 5u * vt_pair_bytes + kWakeVtPrefixBytes;
  uint32_t hl_eng_vt_ptr_va = vt_bss_va + 5u * vt_pair_bytes + dsp_vt_bytes + kWakeVtPrefixBytes;

  /* Vtable copies live in .bss and are lazily cloned by clone_vtable_if_zero inside the stub. */
  (void)dsp_vt_fo;
  (void)eng_vt_fo;
  (void)st_dsp_vt_fo;
  (void)st_eng_vt_fo;
  (void)d2_dsp_vt_fo;
  (void)d2_eng_vt_fo;
  (void)mb_dsp_vt_fo;
  (void)mb_eng_vt_fo;
  (void)hl_dsp_vt_fo;
  (void)hl_eng_vt_fo;
  memcpy(data + alloc.cave_off, stub_bin, stub_len);

  if (is_veneer_mode)
  {
    /* Compact veneer stub: +0x60 holds .bss pointer to libnam_hook.so's g_fx_dispatch_table. */
    wr32(data, (size_t)alloc.cave_off + 0x60u, proc_slot);
  }
  else
  {
    /* Populate Wake (+0x60..+0x7c), RockStar (+0x90..+0xa8), Space Tape (+0xd4..+0xec),
     * 2290 Dynamic (+0xf0..+0x108), Memory BBD (+0x10c..+0x124), Hyper Luminal (+0x128..+0x140). */
    wr32(data, (size_t)alloc.cave_off + 0x60u, proc_slot);
    wr32(data, (size_t)alloc.cave_off + 0x64u, ui_slot);
    wr32(data, (size_t)alloc.cave_off + 0x68u, dsp_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x6cu, eng_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x78u, dspmod_ptr_slot);
    wr32(data, (size_t)alloc.cave_off + 0x7cu, alloc.cave_vaddr + str_rel);

    wr32(data, (size_t)alloc.cave_off + 0x90u, rs_proc_slot);
    wr32(data, (size_t)alloc.cave_off + 0x94u, rs_dsp_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x98u, rs_eng_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0xa8u, alloc.cave_vaddr + rs_str_rel);

    wr32(data, (size_t)alloc.cave_off + 0xd4u, st_proc_slot);
    wr32(data, (size_t)alloc.cave_off + 0xd8u, st_dsp_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0xdcu, st_eng_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0xecu, alloc.cave_vaddr + st_str_rel);

    wr32(data, (size_t)alloc.cave_off + 0xf0u, d2_proc_slot);
    wr32(data, (size_t)alloc.cave_off + 0xf4u, d2_dsp_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0xf8u, d2_eng_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x108u, alloc.cave_vaddr + d2_str_rel);

    wr32(data, (size_t)alloc.cave_off + 0x10cu, mb_proc_slot);
    wr32(data, (size_t)alloc.cave_off + 0x110u, mb_dsp_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x114u, mb_eng_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x124u, alloc.cave_vaddr + mb_str_rel);

    wr32(data, (size_t)alloc.cave_off + 0x128u, hl_proc_slot);
    wr32(data, (size_t)alloc.cave_off + 0x12cu, hl_dsp_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x130u, hl_eng_vt_ptr_va);
    wr32(data, (size_t)alloc.cave_off + 0x140u, alloc.cave_vaddr + hl_str_rel);
  }

  static const uint32_t kBxIp = 0xe12fff1cu;
  static const uint32_t kBlxIp = 0xe12fff3cu;
  static const uint32_t kArmNop = 0xe1a00000u;

  for (size_t i = 0; i < sizeof(kDetours) / sizeof(kDetours[0]); ++i)
  {
    const WakeDetourSpec* s = &kDetours[i];
    uint32_t target = alloc.cave_vaddr + s->veneer_off;
    uint32_t fo = s->va - VADDR_BASE;
    wr32(data, (size_t)fo + 0u, encode_movw_ip(target));
    wr32(data, (size_t)fo + 4u, encode_movt_ip(target));
    wr32(data, (size_t)fo + 8u, s->use_blx ? kBlxIp : kBxIp);
    if (s->words == 4u)
      wr32(data, (size_t)fo + 12u, kArmNop);
  }

  for (size_t i = 0; i < sizeof(kBoundsPatches) / sizeof(kBoundsPatches[0]); ++i)
  {
    const WakeWordPatchSpec* b = &kBoundsPatches[i];
    wr32(data, (size_t)(b->va - VADDR_BASE), b->replacement);
  }

  result->process_slot_addr = proc_slot;
  result->ui_desc_slot_addr = ui_slot;
  result->rockstar_process_slot_addr = rs_proc_slot;
  result->spacetape_process_slot_addr = st_proc_slot;
  result->delay2290_process_slot_addr = d2_proc_slot;
  result->memorybbd_process_slot_addr = mb_proc_slot;
  result->hyperluminal_process_slot_addr = hl_proc_slot;
  result->stub_vaddr = alloc.cave_vaddr;
  result->dspmodule_vtable_vaddr = dsp_vt_ptr_va;
  result->engine_vtable_vaddr = eng_vt_ptr_va;
  result->rockstar_dspmodule_vtable_vaddr = rs_dsp_vt_ptr_va;
  result->rockstar_engine_vtable_vaddr = rs_eng_vt_ptr_va;
  return true;
}
