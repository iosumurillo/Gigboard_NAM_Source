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
