#include <mem/mmu.h>
#include <scheduler/process.h>
#include <elf.h>
#include <sys/types.h>
#include <terminal/printf.h>
#include <sys/std.h>

bool is_elf_valid(Elf64_Ehdr* hdr) {
    if (!hdr) return false;
    if (*(u32*)&hdr->e_ident[0] != *(u32*)ELFMAG) return false;
    return true;
}

bool is_elf_supported(Elf64_Ehdr *hdr) {
	if (!is_elf_valid(hdr)) {
		printf("Invalid ELF File.\n");
		return false;
	}
	if (hdr->e_ident[EI_CLASS] != ELFCLASS64) {
		printf("Unsupported ELF File Class.\n");
		return false;
	}
	if (hdr->e_ident[EI_DATA] != ELFDATA2LSB) {
		printf("Unsupported ELF File byte order.\n");
		return false;
	}
	if (hdr->e_machine != EM_X86_64) {
		printf("Unsupported ELF File target.\n");
		return false;
	}
	if (hdr->e_ident[EI_VERSION] != EV_CURRENT) {
		printf("Unsupported ELF File version.\n");
		return false;
	}
	if (hdr->e_type != ET_REL && hdr->e_type != ET_EXEC) {
		printf("Unsupported ELF File type.\n");
		return false;
	}

	return true;
}

// Helpers
static Elf64_Shdr* elf_sheader(Elf64_Ehdr* hdr) { return (Elf64_Shdr*)((u64)hdr + hdr->e_shoff); }
static Elf64_Shdr* elf_section(Elf64_Ehdr* hdr, int idx) { return &elf_sheader(hdr)[idx]; }

static char* elf_str_table(Elf64_Ehdr* hdr) {
	if (hdr->e_shstrndx == SHN_UNDEF) return NULL;
	return (char*)hdr + elf_section(hdr, hdr->e_shstrndx)->sh_offset;
}

static char* elf_lookup_string(Elf64_Ehdr* hdr, int offset) {
	char* strtab = elf_str_table(hdr);
	if (strtab == NULL) return NULL;
	return strtab + offset;
}

static Elf64_Sym* elf_lookup_symbol() {
	return NULL;
}

static u64 elf_get_symval(Elf64_Ehdr* hdr, int table, u32 idx) {
	if(table == SHN_UNDEF || idx == SHN_UNDEF) return 0;
	Elf64_Shdr* symtab = elf_section(hdr, table);
	if (!symtab->sh_entsize) return -1;

	u32 symtab_entries = symtab->sh_size / symtab->sh_entsize;
	if (idx >= symtab_entries) {
		printf("Symbol Index out of Range (%d:%u).\n", table, idx);
		return -1;
	}

	u64 symaddr = (u64)hdr + symtab->sh_offset; // Was truncated to an int
	Elf64_Sym* symbol = &((Elf64_Sym*)symaddr)[idx];

    if(symbol->st_shndx == SHN_UNDEF) {
        // External symbol, lookup value
        Elf64_Shdr* strtab = elf_section(hdr, symtab->sh_link);
        const char* name = (const char *)hdr + strtab->sh_offset + symbol->st_name;

        void* target = elf_lookup_symbol( /* name */ );

        if (target == NULL) {
            // Extern symbol not found
            if (ELF64_ST_BIND(symbol->st_info) & STB_WEAK) {
                // Weak symbol initialized as 0
                return 0;
            } else {
                printf("Undefined External Symbol : %s.\n", name);
                return -1;
            }
        } else {
            return (u64)target;
        }
    } else if(symbol->st_shndx == SHN_ABS) {
		// Absolute symbol
		return symbol->st_value;
	} else {
		// Internally defined symbol
		Elf64_Shdr* target = elf_section(hdr, symbol->st_shndx);
		return (u64)hdr + symbol->st_value + target->sh_offset;
	}

    return -1;
}

void elf_load_stage1(Elf64_Ehdr* hdr) {
	Elf64_Shdr* shdr = elf_sheader(hdr);

	for (u32 i = 0; i < hdr->e_shnum; i++) {
		Elf64_Shdr* section = &shdr[i];

		// printf ("%d\n", section->sh_type);
		if (section->sh_type == SHT_NOBITS) {
			if (!section->sh_size) continue;

			if (section->sh_flags & SHF_ALLOC) {
				void* m = kmalloc(section->sh_size);
				if (!m) {
					printf("Not enough memory for a section (%llu).\n", section->sh_size);
					continue;
				}
				memset(m, 0, section->sh_size);

				section->sh_offset = (u64)m - (u64)hdr;
				printf("Allocated memory for a section (%llu).\n", section->sh_size);
			}
		}
	}
}

static int elf_apply_reloc(Elf64_Ehdr* hdr, Elf64_Shdr* reltab, u64 r_offset, u64 r_info, i64 addend, bool has_addend);
int elf_load_stage2(Elf64_Ehdr* hdr) {
	Elf64_Shdr* shdr = elf_sheader(hdr);

	for (u32 i = 0; i < hdr->e_shnum; i++) {
		Elf64_Shdr* section = &shdr[i];

		// x86_64 objects use SHT_RELA, SHT_REL keeps the addend in the target
		if ((section->sh_type != SHT_REL && section->sh_type != SHT_RELA) || !section->sh_entsize)
			continue;

		for (u64 idx = 0; idx < section->sh_size / section->sh_entsize; idx++) {
			u64 entry = (u64)hdr + section->sh_offset + idx * section->sh_entsize;
			int ret;

			if (section->sh_type == SHT_RELA) {
				Elf64_Rela* rela = (Elf64_Rela*)entry;
				ret = elf_apply_reloc(hdr, section, rela->r_offset, rela->r_info, rela->r_addend, true);
			} else {
				Elf64_Rel* rel = (Elf64_Rel*)entry;
				ret = elf_apply_reloc(hdr, section, rel->r_offset, rel->r_info, 0, false);
			}

			if (ret == -1) {
				printf("Failed to relocate symbol.\n");
				return -1;
			}
		}
	}
	return 0;
}

int elf_do_reloc(Elf64_Ehdr* hdr, Elf64_Rel* rel, Elf64_Shdr* reltab)
	{ return elf_apply_reloc(hdr, reltab, rel->r_offset, rel->r_info, 0, false); }

/*
	Applies one x86_64 relocation (the old code used the i386 R_386_* semantics, wrote
	64-bit relocations as 32-bit, checked the symbol index of 0 instead of r_info and
	returned the symbol value as an int)
*/
static int elf_apply_reloc(Elf64_Ehdr* hdr, Elf64_Shdr* reltab, u64 r_offset, u64 r_info, i64 addend, bool has_addend) {
	Elf64_Shdr* target = elf_section(hdr, reltab->sh_info);

	u64 addr = (u64)hdr + target->sh_offset;
	u64 place = addr + r_offset;

	u64 symval = 0;
	if (ELF64_R_SYM(r_info) != SHN_UNDEF) {
		symval = elf_get_symval(hdr, reltab->sh_link, ELF64_R_SYM(r_info));
		if (symval == (u64)-1) return -1;
	}

	switch (ELF64_R_TYPE(r_info)) {
		case R_X86_64_NONE:
			break;
		case R_X86_64_64: // S + A
			if (!has_addend) addend = *(i64*)place;
			*(u64*)place = symval + addend;
			break;
		case R_X86_64_PC32:  // S + A - P
		case R_X86_64_PLT32: // No PLT, same as PC32
			if (!has_addend) addend = *(i32*)place;
			*(i32*)place = (i32)(symval + addend - place);
			break;
		case R_X86_64_32:  // S + A (zero extended)
		case R_X86_64_32S: // S + A (sign extended)
			if (!has_addend) addend = *(i32*)place;
			*(u32*)place = (u32)(symval + addend);
			break;
		default:
			// Relocation type not supported, display error and return
			printf("Unsupported Relocation Type (%llu).\n", (u64)ELF64_R_TYPE(r_info));
			return -1;
	}
	return 0;
}

static inline void* elf_load_rel(Elf64_Ehdr *hdr) {
	elf_load_stage1(hdr);
	if(elf_load_stage2(hdr) == -1) {
		printf("Unable to load ELF file.\n");
		return NULL;
	}
	// TODO : Parse the program header (if present)
	return (void*)hdr->e_entry;
}

void* elf_load_file(void* file) {
	Elf64_Ehdr *hdr = (Elf64_Ehdr*)file;
	if(!is_elf_supported(hdr)) {
		printf("ELF File cannot be loaded.\n");
		return NULL;
	}
	switch(hdr->e_type) {
		case ET_EXEC: {
			elf_load_stage1(hdr);
			Elf64_Shdr* shdr = elf_sheader(hdr);

			u64 data = 0;
			for (u32 i = 0; i < hdr->e_shnum; i++) {
				const char* name = elf_lookup_string(hdr, shdr[i].sh_name);
				if (name && name[0] && name[1] == 'd') data = (u64)hdr + shdr[i].sh_offset;
			}
			for (u32 i = 0; i < hdr->e_shnum; i++) {
				const char* name = elf_lookup_string(hdr, shdr[i].sh_name);
				if (name && name[0] && name[1] == 't') {
					// (u64)hdr, not hdr: pointer arithmetic on an Elf64_Ehdr* scaled the offset by 64
					u64 text = (u64)hdr + shdr[i].sh_offset;
					create_process((void*)text, text, (void*)data, data);
				}
			}
			return NULL;
		}
		case ET_REL:
			return elf_load_rel(hdr);
	}
	return NULL;
}
