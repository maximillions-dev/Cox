/* Minimal ELF64 ET_REL. Keep literals in .text with the emitted functions.
 * Direct branches are position independent. Only the tail calls in the
 * two runtime veneers need relocation by the platform linker. */
#include "object.h"
#include <elf.h>
#include <string.h>

enum { TEXT=1, RELOC, SYMBOL, NAMES, STACK, NSECT };

int object_write(FILE *out, int arm, const char *symbol, const unsigned char *data, uint32_t end,
                 uint32_t entry, uint32_t fail_jump, uint32_t op_jump) {
    static const char prefix[]="\0.text\0.rela.text\0.symtab\0.strtab\0.note.GNU-stack\0"
                                "cx_fail\0cx_op";
    enum { STR_TEXT=1, STR_RELA=STR_TEXT+sizeof(".text"),
           STR_SYM=STR_RELA+sizeof(".rela.text"), STR_TAB=STR_SYM+sizeof(".symtab"),
           STR_GNU=STR_TAB+sizeof(".strtab"), STR_FAIL=STR_GNU+sizeof(".note.GNU-stack"),
           STR_OP=STR_FAIL+sizeof("cx_fail"), STR_ENTRY=sizeof(prefix) };
    char names[sizeof(prefix)+160];
    if (!symbol) symbol="cox_entry";
    size_t len=strlen(symbol)+1;
    if (len>sizeof(names)-sizeof(prefix)) return 0;
    memcpy(names,prefix,sizeof(prefix));
    memcpy(names+sizeof(prefix),symbol,len);
    size_t nbytes=sizeof(prefix)+len;
    Elf64_Sym syms[] = {
        {0},
        {.st_name=STR_ENTRY,.st_info=ELF64_ST_INFO(STB_GLOBAL,STT_FUNC),
         .st_shndx=TEXT,.st_value=entry-COX_HEADER},
        {.st_name=STR_FAIL,.st_info=ELF64_ST_INFO(STB_GLOBAL,STT_FUNC)},
        {.st_name=STR_OP,.st_info=ELF64_ST_INFO(STB_GLOBAL,STT_FUNC)}
    };
    unsigned type=arm ? R_AARCH64_JUMP26 : R_X86_64_PLT32;
    Elf64_Rela rel[] = {
        {.r_offset=fail_jump-COX_HEADER,.r_info=ELF64_R_INFO(2,type),.r_addend=arm ? 0 : -4},
        {.r_offset=op_jump-COX_HEADER,.r_info=ELF64_R_INFO(3,type),.r_addend=arm ? 0 : -4}
    };
    size_t reloc=((size_t)end+7)&~(size_t)7, sym=reloc+sizeof(rel), str=sym+sizeof(syms);
    size_t sect=(str+nbytes+7)&~(size_t)7;
    Elf64_Shdr sections[NSECT]={
        [TEXT]={.sh_name=STR_TEXT,.sh_type=SHT_PROGBITS,.sh_flags=SHF_ALLOC|SHF_EXECINSTR,
                .sh_offset=COX_HEADER,.sh_size=end-COX_HEADER,.sh_addralign=16},
        [RELOC]={.sh_name=STR_RELA,.sh_type=SHT_RELA,.sh_link=SYMBOL,.sh_info=TEXT,
                 .sh_offset=reloc,.sh_size=sizeof(rel),.sh_addralign=8,.sh_entsize=sizeof(*rel)},
        [SYMBOL]={.sh_name=STR_SYM,.sh_type=SHT_SYMTAB,.sh_link=NAMES,.sh_info=1,
                  .sh_offset=sym,.sh_size=sizeof(syms),.sh_addralign=8,.sh_entsize=sizeof(*syms)},
        [NAMES]={.sh_name=STR_TAB,.sh_type=SHT_STRTAB,.sh_offset=str,
                 .sh_size=nbytes,.sh_addralign=1},
        [STACK]={.sh_name=STR_GNU,.sh_type=SHT_PROGBITS,.sh_offset=str,.sh_addralign=1}
    };
    Elf64_Ehdr h={
        .e_ident={ELFMAG0,ELFMAG1,ELFMAG2,ELFMAG3,ELFCLASS64,ELFDATA2LSB,EV_CURRENT},
        .e_type=ET_REL,.e_machine=arm ? EM_AARCH64 : EM_X86_64,.e_version=EV_CURRENT,
        .e_shoff=sect,.e_ehsize=sizeof h,.e_shentsize=sizeof(*sections),
        .e_shnum=NSECT,.e_shstrndx=NAMES
    };
    unsigned char header[COX_HEADER]={0}, zero[8]={0};
    memcpy(header,&h,sizeof h);
    memcpy(header+232,"COX-OBJ1",8);
    return fwrite(header,1,sizeof header,out)==sizeof header &&
           fwrite(data+COX_HEADER,1,end-COX_HEADER,out)==end-COX_HEADER &&
           fwrite(zero,1,reloc-end,out)==reloc-end &&
           fwrite(rel,1,sizeof rel,out)==sizeof rel && fwrite(syms,1,sizeof syms,out)==sizeof syms &&
           fwrite(names,1,nbytes,out)==nbytes &&
           fwrite(zero,1,sect-str-nbytes,out)==sect-str-nbytes &&
           fwrite(sections,1,sizeof sections,out)==sizeof sections;
}
