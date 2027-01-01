/**************************************************************************/
/*  switch_android_elf.c                                                  */
/**************************************************************************/

#include "switch_android_elf.h"

#include <stdio.h>
#include <string.h>

typedef struct {
	uint8_t ident[16];
	uint16_t type, machine;
	uint32_t version;
	uint64_t entry, phoff, shoff;
	uint32_t flags;
	uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} Ehdr;

typedef struct {
	uint32_t type, flags;
	uint64_t offset, vaddr, paddr, filesz, memsz, align;
} Phdr;

typedef struct {
	int64_t tag;
	uint64_t val;
} Dyn;

typedef struct {
	uint32_t name;
	uint8_t info, other;
	uint16_t shndx;
	uint64_t value, size;
} Sym;

typedef struct {
	uint64_t offset, info;
	int64_t addend;
} Rela;

enum {
	PT_LOAD_ = 1,
	PT_DYNAMIC_ = 2,
	PT_TLS_ = 7,

	DT_NEEDED_ = 1,
	DT_PLTRELSZ_ = 2,
	DT_HASH_ = 4,
	DT_STRTAB_ = 5,
	DT_SYMTAB_ = 6,
	DT_RELA_ = 7,
	DT_RELASZ_ = 8,
	DT_STRSZ_ = 10,
	DT_INIT_ = 12,
	DT_JMPREL_ = 23,
	DT_INIT_ARRAY_ = 25,
	DT_INIT_ARRAYSZ_ = 27,
	DT_RELRSZ_ = 35,
	DT_RELR_ = 36,
	DT_ANDROID_RELA_ = 0x60000011,
	DT_ANDROID_RELR_ = 0x6fffe000,
	DT_ANDROID_RELRSZ_ = 0x6fffe001,
	DT_GNU_HASH_ = 0x6ffffef5,

	R_ABS64 = 257,
	R_GLOB_DAT = 1025,
	R_JUMP_SLOT = 1026,
	R_RELATIVE = 1027,
};

#define THUNK_SIZE 32u
#define MAX_THUNKS 2048u // Functions nobody provides, see _add_thunk().
#define THUNK_BYTES (MAX_THUNKS * THUNK_SIZE)
#define PAGE_UP(m_x) (((m_x) + ANDROID_ELF_PAGE - 1) & ~(uint64_t)(ANDROID_ELF_PAGE - 1))
#define FAIL(...)                                          \
	do {                                                   \
		snprintf(r_error, p_error_size, __VA_ARGS__);      \
		return 0;                                          \
	} while (0)

static bool _headers(const uint8_t *p_file, size_t p_size, Ehdr *r_eh, uint64_t *r_top, char *r_error, size_t p_error_size) {
	if (p_size < sizeof(Ehdr)) {
		FAIL("the file is too small");
	}
	memcpy(r_eh, p_file, sizeof(Ehdr));
	if (memcmp(r_eh->ident, "\177ELF\2\1", 6) != 0) {
		FAIL("not a 64-bit ELF file");
	}
	if (r_eh->type != 3 || r_eh->machine != 183) {
		FAIL("not an arm64 shared library");
	}
	if (r_eh->phentsize != sizeof(Phdr) || r_eh->phnum == 0 || r_eh->phoff > p_size || (uint64_t)r_eh->phnum * sizeof(Phdr) > p_size - r_eh->phoff) {
		FAIL("broken program headers");
	}
	*r_top = 0;
	for (int i = 0; i < r_eh->phnum; i++) {
		Phdr ph;
		memcpy(&ph, p_file + r_eh->phoff + i * sizeof(Phdr), sizeof(ph));
		if (ph.type == PT_TLS_) {
			FAIL("it uses thread-local storage of a newer Android (ELF TLS), which isn't supported");
		}
		if (ph.type != PT_LOAD_) {
			continue;
		}
		if (ph.offset > p_size || ph.filesz > p_size - ph.offset || ph.filesz > ph.memsz || ph.vaddr > 0x40000000 || ph.memsz > 0x40000000) {
			FAIL("broken segments");
		}
		if (ph.vaddr + ph.memsz > *r_top) {
			*r_top = ph.vaddr + ph.memsz;
		}
	}
	if (*r_top == 0) {
		FAIL("no segments");
	}
	return true;
}


static const Dyn *_dynamic(const AndroidElf *p_elf, uint64_t *r_count) {
	for (int i = 0; i < p_elf->phnum; i++) {
		Phdr ph;
		memcpy(&ph, p_elf->phdrs + i * sizeof(Phdr), sizeof(ph));
		if (ph.type == PT_DYNAMIC_ && ph.vaddr + ph.memsz <= p_elf->lib_size) {
			*r_count = ph.memsz / sizeof(Dyn);
			return (const Dyn *)(p_elf->work + ph.vaddr);
		}
	}
	return NULL;
}

static uint64_t _dyn(const AndroidElf *p_elf, int64_t p_tag) {
	uint64_t count = 0;
	const Dyn *dyn = _dynamic(p_elf, &count);
	for (uint64_t i = 0; dyn && i < count && dyn[i].tag != 0; i++) {
		if (dyn[i].tag == p_tag) {
			return dyn[i].val;
		}
	}
	return 0;
}


size_t android_elf_measure(const uint8_t *p_file, size_t p_size, char *r_error, size_t p_error_size) {
	Ehdr eh;
	uint64_t top;
	if (!_headers(p_file, p_size, &eh, &top, r_error, p_error_size)) {
		return 0;
	}
	return PAGE_UP(top) + THUNK_BYTES + ANDROID_ELF_PAGE;
}

bool android_elf_load(AndroidElf *r_elf, const char *p_name, const uint8_t *p_file, size_t p_size, uint8_t *p_work, uint64_t p_base, char *r_error, size_t p_error_size) {
	Ehdr eh;
	uint64_t top;
	if (!_headers(p_file, p_size, &eh, &top, r_error, p_error_size)) {
		return false;
	}
	memset(r_elf, 0, sizeof(*r_elf));
	snprintf(r_elf->name, sizeof(r_elf->name), "%s", p_name);
	r_elf->work = p_work;
	r_elf->base = p_base;
	r_elf->lib_size = PAGE_UP(top);
	r_elf->thunks_offset = r_elf->lib_size;
	r_elf->tls_offset = r_elf->thunks_offset + THUNK_BYTES;
	r_elf->image_size = r_elf->tls_offset + ANDROID_ELF_PAGE;
	r_elf->phnum = eh.phnum;

	for (int i = 0; i < eh.phnum; i++) {
		Phdr ph;
		memcpy(&ph, p_file + eh.phoff + i * sizeof(Phdr), sizeof(ph));
		if (ph.type != PT_LOAD_) {
			continue;
		}
		memcpy(p_work + ph.vaddr, p_file + ph.offset, ph.filesz);
		if (eh.phoff >= ph.offset && eh.phoff + eh.phnum * sizeof(Phdr) <= ph.offset + ph.filesz) {
			r_elf->phdr_vaddr = eh.phoff - ph.offset + ph.vaddr;
			r_elf->phdrs = p_work + r_elf->phdr_vaddr;
		}
	}
	if (!r_elf->phdrs) {
		FAIL("the program headers aren't part of the image");
	}

	const uint64_t strtab = _dyn(r_elf, DT_STRTAB_);
	const uint64_t symtab = _dyn(r_elf, DT_SYMTAB_);
	if (!strtab || !symtab || strtab >= r_elf->lib_size || symtab >= r_elf->lib_size) {
		FAIL("no symbol table");
	}
	r_elf->strtab = (const char *)p_work + strtab;
	r_elf->symtab = p_work + symtab;

	const uint64_t hash = _dyn(r_elf, DT_HASH_);
	const uint64_t gnu_hash = _dyn(r_elf, DT_GNU_HASH_);
	if (hash && hash + 8 <= r_elf->lib_size) {
		r_elf->sym_count = ((const uint32_t *)(p_work + hash))[1];
	} else if (gnu_hash && gnu_hash + 16 <= r_elf->lib_size) {
		const uint32_t *gh = (const uint32_t *)(p_work + gnu_hash);
		const uint32_t nbuckets = gh[0], symoffset = gh[1], bloom = gh[2];
		const uint32_t *buckets = gh + 4 + (size_t)bloom * 2;
		const uint32_t *chain = buckets + nbuckets;
		uint32_t last = 0;
		for (uint32_t i = 0; i < nbuckets; i++) {
			if (buckets[i] > last) {
				last = buckets[i];
			}
		}
		if (last >= symoffset) {
			while (!(chain[last - symoffset] & 1)) {
				last++;
			}
			last++;
		} else {
			last = symoffset;
		}
		r_elf->sym_count = last;
	} else {
		FAIL("no symbol hash table");
	}
	if (symtab + (uint64_t)r_elf->sym_count * sizeof(Sym) > r_elf->lib_size) {
		FAIL("broken symbol table");
	}

	r_elf->init = _dyn(r_elf, DT_INIT_);
	r_elf->init_array = _dyn(r_elf, DT_INIT_ARRAY_);
	r_elf->init_array_count = _dyn(r_elf, DT_INIT_ARRAYSZ_) / 8;

	uint64_t count = 0;
	const Dyn *dyn = _dynamic(r_elf, &count);
	for (uint64_t i = 0; i < count && dyn[i].tag != 0; i++) {
		if (dyn[i].tag == DT_NEEDED_ && r_elf->needed_count < ANDROID_ELF_MAX_NEEDED) {
			r_elf->needed[r_elf->needed_count++] = dyn[i].val;
		}
	}
	return true;
}

const char *android_elf_needed(const AndroidElf *p_elf, int p_index) {
	return p_index < p_elf->needed_count ? p_elf->strtab + p_elf->needed[p_index] : NULL;
}

uint64_t android_elf_symbol(const AndroidElf *p_elf, const char *p_name) {
	const Sym *syms = (const Sym *)p_elf->symtab;
	for (uint32_t i = 1; i < p_elf->sym_count; i++) {
		if (syms[i].shndx != 0 && (syms[i].info >> 4) != 0 && strcmp(p_elf->strtab + syms[i].name, p_name) == 0) {
			return p_elf->base + syms[i].value;
		}
	}
	return 0;
}

// ldr x0, name; ldr x17, handler; br x17
static uint64_t _add_thunk(AndroidElf *p_elf, uint64_t p_name, uint64_t p_handler) {
	if (p_elf->thunks_size + THUNK_SIZE > THUNK_BYTES) {
		return 0;
	}
	const size_t at = p_elf->thunks_offset + p_elf->thunks_size;
	const uint32_t code[4] = { 0x58000080, 0x580000b1, 0xd61f0220, 0xd503201f };
	memcpy(p_elf->work + at, code, sizeof(code));
	memcpy(p_elf->work + at + 16, &p_name, 8);
	memcpy(p_elf->work + at + 24, &p_handler, 8);
	p_elf->thunks_size += THUNK_SIZE;
	return p_elf->base + at;
}

bool android_elf_link(AndroidElf *p_elf, AndroidElfResolve p_resolve, AndroidElfMissing p_report, void *p_user, uint64_t p_missing_handler, char *r_error, size_t p_error_size) {
	uint8_t *work = p_elf->work;
	if (_dyn(p_elf, DT_ANDROID_RELA_)) {
		FAIL("its relocations are packed (APS2), which isn't supported");
	}

	// RELR: relative relocations as a bitmap.
	uint64_t relr = _dyn(p_elf, DT_RELR_), relr_size = _dyn(p_elf, DT_RELRSZ_);
	if (!relr) {
		relr = _dyn(p_elf, DT_ANDROID_RELR_);
		relr_size = _dyn(p_elf, DT_ANDROID_RELRSZ_);
	}
	if (relr && relr + relr_size <= p_elf->lib_size) {
		const uint64_t *entries = (const uint64_t *)(work + relr);
		uint64_t where = 0;
		for (uint64_t i = 0; i < relr_size / 8; i++) {
			const uint64_t entry = entries[i];
			if ((entry & 1) == 0) {
				if (entry + 8 > p_elf->lib_size) {
					FAIL("broken relocation");
				}
				*(uint64_t *)(work + entry) += p_elf->base;
				where = entry + 8;
			} else {
				for (int bit = 1; bit < 64; bit++) {
					const uint64_t at = where + (bit - 1) * 8;
					if ((entry >> bit) & 1) {
						if (at + 8 > p_elf->lib_size) {
							FAIL("broken relocation");
						}
						*(uint64_t *)(work + at) += p_elf->base;
					}
				}
				where += 63 * 8;
			}
		}
	}

	const uint64_t tables[2] = { _dyn(p_elf, DT_RELA_), _dyn(p_elf, DT_JMPREL_) };
	const uint64_t sizes[2] = { _dyn(p_elf, DT_RELASZ_), _dyn(p_elf, DT_PLTRELSZ_) };
	const Sym *syms = (const Sym *)p_elf->symtab;
	// A symbol is usually in several relocations in a row: remember the last one.
	uint32_t last_sym = 0;
	uint64_t last_addr = 0;
	for (int t = 0; t < 2; t++) {
		if (!tables[t] || tables[t] + sizes[t] > p_elf->lib_size) {
			continue;
		}
		const Rela *rela = (const Rela *)(work + tables[t]);
		for (uint64_t i = 0; i < sizes[t] / sizeof(Rela); i++) {
			const uint32_t type = (uint32_t)rela[i].info;
			const uint32_t sym = (uint32_t)(rela[i].info >> 32);
			if (type == 0) {
				continue;
			}
			if (rela[i].offset + 8 > p_elf->lib_size || sym >= p_elf->sym_count) {
				FAIL("broken relocation");
			}
			uint64_t *where = (uint64_t *)(work + rela[i].offset);
			if (type == R_RELATIVE) {
				*where = p_elf->base + rela[i].addend;
				continue;
			}
			if (type != R_ABS64 && type != R_GLOB_DAT && type != R_JUMP_SLOT) {
				FAIL("relocation type %u isn't supported", type);
			}
			uint64_t addr = 0;
			if (sym == 0) {
				addr = p_elf->base;
			} else if (sym == last_sym) {
				addr = last_addr;
			} else {
				const Sym *s = &syms[sym];
				const char *name = p_elf->strtab + s->name;
				if (s->shndx != 0) {
					addr = p_elf->base + s->value;
				} else {
					addr = p_resolve(name, p_user);
				}
				if (!addr && (s->info >> 4) != 2) { // Weak ones may stay 0.
					if ((s->info & 15) == 1) {
						FAIL("it needs the variable '%s', which the Switch doesn't have", name);
					}
					addr = _add_thunk(p_elf, p_elf->base + (uint64_t)((const uint8_t *)name - work), p_missing_handler);
					if (!addr) {
						FAIL("it needs too many functions the Switch doesn't have");
					}
					p_elf->missing++;
					if (p_report) {
						p_report(name, p_user);
					}
				}
				last_sym = sym;
				last_addr = addr;
			}
			*where = addr ? addr + rela[i].addend : 0;
		}
	}

	// Code fixes. Android keeps the stack protector's value (and more) behind
	// tpidr_el0, which is 0 on the Switch: point it at a page of our own, in
	// every thread, by turning "mrs xN, tpidr_el0" into "adrp xN, page".
	// A direct Linux system call becomes "not implemented" (-ENOSYS).
	const uint64_t tls = p_elf->tls_offset;
	for (int i = 0; i < p_elf->phnum; i++) {
		Phdr ph;
		memcpy(&ph, p_elf->phdrs + i * sizeof(Phdr), sizeof(ph));
		if (ph.type != PT_LOAD_ || !(ph.flags & 1)) {
			continue;
		}
		for (uint64_t at = (ph.vaddr + 3) & ~3ull; at + 4 <= ph.vaddr + ph.filesz; at += 4) {
			uint32_t *insn = (uint32_t *)(work + at);
			if ((*insn & ~31u) == 0xd53bd040u) {
				const uint32_t pages = (uint32_t)((tls >> 12) - (at >> 12));
				*insn = 0x90000000u | ((pages & 3) << 29) | (((pages >> 2) & 0x7ffff) << 5) | (*insn & 31);
				p_elf->tls_patched++;
			} else if (*insn == 0xd4000001u) {
				*insn = 0x928004a0u; // mov x0, #-38
				p_elf->svc_patched++;
			}
		}
	}
	const uint64_t canary = 0x5a17c0de9e3779b9ull & ~0xffull;
	memcpy(work + tls + 0x28, &canary, 8); // TLS_SLOT_STACK_GUARD.
	return true;
}

int android_elf_page_flags(const AndroidElf *p_elf, size_t p_offset) {
	if (p_offset >= p_elf->tls_offset) {
		return ANDROID_ELF_R | ANDROID_ELF_W;
	}
	if (p_offset >= p_elf->thunks_offset) {
		return ANDROID_ELF_R | ANDROID_ELF_X;
	}
	int flags = 0;
	for (int i = 0; i < p_elf->phnum; i++) {
		Phdr ph;
		memcpy(&ph, p_elf->phdrs + i * sizeof(Phdr), sizeof(ph));
		if (ph.type == PT_LOAD_ && p_offset + ANDROID_ELF_PAGE > ph.vaddr && p_offset < ph.vaddr + ph.memsz) {
			flags |= ((ph.flags & 4) ? ANDROID_ELF_R : 0) | ((ph.flags & 2) ? ANDROID_ELF_W : 0) | ((ph.flags & 1) ? ANDROID_ELF_X : 0);
		}
	}
	return flags;
}

void android_elf_moved(AndroidElf *p_elf) {
	uint8_t *image = (uint8_t *)(uintptr_t)p_elf->base;
	p_elf->phdrs = image + p_elf->phdr_vaddr;
	p_elf->strtab = (const char *)image + ((const uint8_t *)p_elf->strtab - p_elf->work);
	p_elf->symtab = image + (p_elf->symtab - p_elf->work);
	p_elf->work = image;
}
