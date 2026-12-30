/* Cox AArch64 machine-code emitter. Verified stack depths give every
 * temporary a fixed home. x19 holds the frame, x20 the arena limit, x21
 * the remaining call budget, x22..x27 the first six locals. x0 caches
 * the top expression until an incoming edge, call or spill. x18 stays
 * untouched on Android. All calls preserve the 16-byte SP alignment. */
#include "ir.h"
#include "object.h"
#include "arm64_rt.h"
#include "arm64_core_rt.h"
#include <elf.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

enum { EQ=0, NE=1, HS=2, MI=4, VS=6, HI=8, GE=10, LT=11, GT=12, LE=13 };
enum { INIT, ALLOC, EXIT, FAIL, OP, NHELPERS };
typedef struct { uint32_t pos, pending; bool live; } Label;
typedef struct {
    unsigned char *buf;
    uint32_t n, cap, entry;
    Label *func, *pc, helper[NHELPERS], trap[FAULT_INVALID+1];
    uint32_t *lit;
    int promoted;
    bool extended;
    jmp_buf error;
} Arm;

static _Noreturn void fail(Arm *a, const char *msg) {
    fprintf(stderr,"cox: cannot emit arm64: %s\n",msg);
    longjmp(a->error,1);
}

static void *allocate(Arm *a, int n, size_t width) {
    void *p = calloc(n ? (size_t)n : 1, width);
    if (!p) fail(a,"out of memory");
    return p;
}

static void bytes(Arm *a, const void *p, size_t size) {
    /* Local b/bl displacement is a signed 26-bit word offset. */
    if (size > (1u<<27)-a->n) fail(a,"image exceeds the 128 MiB branch range");
    if (a->n+size > a->cap) {
        uint32_t cap = a->cap ? a->cap : 16384;
        while (cap < a->n+size) cap *= 2;
        void *newbuf = realloc(a->buf,cap);
        if (!newbuf) fail(a,"out of memory");
        a->buf = newbuf;
        a->cap = cap;
    }
    memcpy(a->buf+a->n,p,size);
    a->n += (uint32_t)size;
}
static void emit(Arm *a, uint32_t insn) { bytes(a,&insn,4); }
static void pad(Arm *a, unsigned align) {
    static const unsigned char zero[4096]={0};
    bytes(a,zero,(-a->n)&(align-1));
}
static uint32_t branch_bits(uint32_t from, uint32_t dest, bool link) {
    return (link ? 0x94000000u : 0x14000000u) | (((dest-from)>>2)&0x3ffffffu);
}
static void jump(Arm *a, Label *l, bool link) {
    if (l->pos) emit(a,branch_bits(a->n,l->pos,link));
    else {
        uint32_t pos=a->n;
        emit(a,l->pending | (link ? 0x80000000u : 0));
        l->pending=pos;
    }
}
static void define(Arm *a, Label *l, uint32_t addr) {
    l->pos=addr;
    while (l->pending) {
        uint32_t pos=l->pending, next;
        memcpy(&next,a->buf+pos,4);
        l->pending=next&0x7fffffffu;
        uint32_t op=branch_bits(pos,addr,next>>31);
        memcpy(a->buf+pos,&op,4);
    }
}
static void mark(Arm *a, Label *l) { define(a,l,a->n); }
static void cond(Arm *a, unsigned cc, Label *dest) {
    /* Use a single b.cond for small backwards edges. The inverse short
       condition plus unconditional b can reach the whole image. */
    if (dest->pos && a->n-dest->pos <= 1048576) {
        emit(a,0x54000000|(((dest->pos-a->n)>>2)&0x7ffff)<<5|cc);
    } else {
        emit(a,0x54000040|(cc^1));
        jump(a,dest,false);
    }
}
static void mov(Arm *a,unsigned d,unsigned s) {
    if (d!=s) emit(a,0xaa0003e0|(s<<16)|d);
}
static void imm(Arm *a,unsigned d,uint64_t value) {
    /* MOVZ followed by only the necessary MOVK fragments. */
    bool first=true;
    for (unsigned i=0;i<4;i++) {
        unsigned part=(unsigned)(value>>(16*i))&65535;
        if (!part && (i<3 || !first)) continue;
        emit(a,(first ? 0xd2800000u : 0xf2800000u)|(i<<21)|(part<<5)|d);
        first=false;
    }
}
static void pair(Arm *a, bool save, unsigned r1, unsigned r2) {
    emit(a,(save ? 0xa9bf03e0 : 0xa8c103e0)|(r2<<10)|r1);
}
static void address(Arm *a, unsigned d, unsigned slot) {
    unsigned off=slot*8;
    if (off>=4096) {
        emit(a,0x91400000|((off>>12)<<10)|(19<<5)|d);
        if (off&4095) emit(a,0x91000000|((off&4095)<<10)|(d<<5)|d);
    } else emit(a,0x91000000|(off<<10)|(19<<5)|d);
}
static void access_slot(Arm *a, bool store, unsigned r, int slot) {
    if (slot<a->promoted) {
        if (store) mov(a,22+slot,r);
        else mov(a,r,22+slot);
    } else {
        unsigned base=19;
        if (slot>=4096) { address(a,15,slot); base=15; slot=0; }
        emit(a,(store ? 0xf9000000 : 0xf9400000)|((uint32_t)slot<<10)|(base<<5)|r);
    }
}
static void load(Arm *a,unsigned r,int slot) { access_slot(a,false,r,slot); }
static void store(Arm *a,int slot) { access_slot(a,true,0,slot); }

static void fault(Arm *a, int code) {
    mark(a,&a->trap[code]);
    imm(a,0,code);
    jump(a,&a->helper[FAIL],true);
}
static void check(Arm *a,unsigned cc,int code,uint32_t line) {
    /* Immediate moves preserve NZCV. The error path takes x1 as line. */
    imm(a,1,line);
    cond(a,cc,&a->trap[code]);
}
static void start(Arm *a,int entry,bool object,int slots) {
    a->entry=a->n;
    if (object) {
        pair(a,true,29,30);
        pair(a,true,20,21);
    } else {
        emit(a,0xf94003e0);                       /* ldr x0,[sp] */
        emit(a,0x910023e1);                       /* add x1,sp,#8 */
        jump(a,&a->helper[INIT],true);
        imm(a,0,CX_STACK_SLOTS*8);
        jump(a,&a->helper[ALLOC],true);
        emit(a,0xf100001f);                       /* cmp x0,0 */
        check(a,EQ,FAULT_MEMORY,0);
    }
    imm(a,1,0);
    imm(a,20,slots*8);
    emit(a,0x8b140014);                           /* add x20,x0,x20 */
    imm(a,21,CX_MAX_DEPTH);
    jump(a,&a->func[entry],true);
    if (object) {
        pair(a,false,20,21);
        pair(a,false,29,30);
        emit(a,0xd65f03c0);
    } else jump(a,&a->helper[EXIT],true);
    fault(a,FAULT_OVERFLOW);
    fault(a,FAULT_STACK);
    fault(a,FAULT_ZERO);
    fault(a,FAULT_BOUNDS);
    if (a->extended) fault(a,FAULT_FLOAT);
    if (!object) fault(a,FAULT_MEMORY);
}

static void prologue(Arm *a, const Function *f) {
    pair(a,true,19,30);
    mov(a,19,0);
    emit(a,0xf10006b5);                           /* subs x21,x21,#1 */
    cond(a,MI,&a->trap[FAULT_STACK]);
    address(a,9,f->nlocals+f->max_stack);
    emit(a,0xeb14013f);                           /* cmp x9,x20 */
    cond(a,HI,&a->trap[FAULT_STACK]);
    int n=f->nlocals<6 ? f->nlocals : 6;
    a->promoted=0;
    for (int i=0;i<n;i+=2) pair(a,true,22+i,23+i);
    for (int i=0;i<n;i++) {
        if (i<f->nargs) load(a,22+i,i);
        else mov(a,22+i,31);
    }
    a->promoted=n;
    int first=f->nargs>n ? f->nargs : n;
    if (first<f->nlocals) {
        address(a,10,first);
        imm(a,11,f->nlocals-first);
        emit(a,0xf800855f);                       /* str xzr,[x10],#8 */
        emit(a,0xf100056b);                       /* subs x11,x11,#1 */
        emit(a,0x54ffffc1);                       /* b.ne .-8 */
    }
}
static void epilogue(Arm *a) {
    emit(a,0x910006b5);                           /* add x21,x21,#1 */
    for (int i=(a->promoted+1)/2;i>0;i--) pair(a,false,20+2*i,21+2*i);
    pair(a,false,19,30);
    emit(a,0xd65f03c0);
}

/* x9 is the left operand and x0 the right. Check both halves of a
 * signed product. SDIV alone silently accepts zero and MIN / -1. */
static void binary(Arm *a,Insn in) {
    switch (in.op) {
    case OP_ADD: emit(a,0xab000120); break;         /* adds x0,x9,x0 */
    case OP_SUB: emit(a,0xeb000120); break;
    case OP_MUL:
        emit(a,0x9b407d2b);                         /* smulh x11,x9,x0 */
        emit(a,0x9b007d20);                         /* mul x0,x9,x0 */
        emit(a,0xeb80fd7f);                         /* cmp x11,x0,asr #63 */
        check(a,NE,FAULT_OVERFLOW,in.line);
        return;
    case OP_DIV: case OP_MOD: {
        emit(a,0xf100001f);
        check(a,EQ,FAULT_ZERO,in.line);
        Label safe={0};
        emit(a,0xb100041f);                         /* cmn x0,#1 */
        cond(a,NE,&safe);
        emit(a,0xf100053f);                         /* cmp x9,#1 */
        cond(a,VS,&a->trap[FAULT_OVERFLOW]);
        mark(a,&safe);
        emit(a,0x9ac00d2b);                         /* sdiv x11,x9,x0 */
        if (in.op==OP_MOD) emit(a,0x9b00a560);       /* msub x0,x11,x0,x9 */
        else mov(a,0,11);
        return;
    }
    default: fail(a,"bad binary op");
    }
    check(a,VS,FAULT_OVERFLOW,in.line);
}

/* See native.c for the signed reciprocal proof. AArch64 SMULH consumes
 * the upper half directly. Preserve x9 as the dividend for MSUB. */
static void constant_div(Arm *a,uint64_t d,bool remainder) {
    if (d==1) { if (remainder) mov(a,0,31); return; }
    unsigned s=63-__builtin_clzll(d);
    mov(a,9,0);
    if ((d & (d-1))==0) {
        emit(a,0x937ffd2b);                        /* asr x11,x9,#63 */
        emit(a,0x8b40012b|(11<<16)|((64-s)<<10)); /* add x11,x9,x11,lsr #(64-s) */
    } else {
        uint64_t m=(uint64_t)(((__uint128_t)1<<(64+s))/d)+1;
        while (s && !(m&1)) { s--; m>>=1; }
        imm(a,10,m);
        emit(a,0x9b4a7d2b);                        /* smulh x11,x9,x10 */
        if (m>INT64_MAX) emit(a,0x8b09016b);       /* add x11,x11,x9 */
    }
    if (s) emit(a,0x9340fd6b|(s<<16));              /* asr x11,x11,#s */
    if (d&(d-1)) emit(a,0x8b49fd6b);               /* add x11,x11,x9,lsr #63 */
    if (remainder) {
        imm(a,10,d);
        emit(a,0x9b0aa560);                        /* msub x0,x11,x10,x9 */
    } else mov(a,0,11);
}

static void primitive(Arm *a,Insn in,int base) {
    imm(a,0,in.a);
    if (in.a==CX_STR) {
        /* Literals precede executable code. Use byte-relative ADR so the
         * object stays valid at any link address, even across pages. */
        uint32_t delta=a->n-a->lit[in.imm];
        emit(a,0x10000001);                      /* adr x1,. */
        imm(a,10,delta);
        emit(a,0xcb0a0021);                      /* sub x1,x1,x10 */
    } else imm(a,1,(uint64_t)in.imm);
    address(a,2,base);
    imm(a,3,in.b);
    imm(a,4,in.line);
    jump(a,&a->helper[OP],true);
}

static void peek(Arm *a,Insn in) {
    load(a,9,in.a);
    if (in.b==CX_LEN_STR || in.b==CX_LEN_ARRAY) {
        emit(a,0xb9401120);                      /* ldr w0,[x9,#16] */
    } else {
        emit(a,0xb940112b);                      /* ldr w11,[x9,#16] */
        emit(a,0xeb0b001f);                      /* cmp x0,x11 */
        check(a,HS,FAULT_BOUNDS,in.line);
        emit(a,0x91006129);                      /* add x9,x9,#24 */
        emit(a,in.b==CX_BYTE ? 0x38606920 : 0xf8607920);
    }
}

/* The slow path owns all three arguments. Mutate in place only for a
 * uniquely owned array of unboxed scalar elements. */
static void set_item(Arm *a,Insn in,int base) {
    Label slow={0}, done={0};
    load(a,9,base);
    load(a,10,base+1);
    emit(a,0xf940052b);                          /* ldr x11,[x9,#8] */
    emit(a,0xf100017f);                          /* cmp x11,#0 */
    cond(a,NE,&slow);
    emit(a,0xf940012b);                          /* ldr x11,[x9] */
    emit(a,0xf100057f);                          /* cmp x11,#1 */
    cond(a,NE,&slow);
    emit(a,0xb940112b);                          /* ldr w11,[x9,#16] */
    emit(a,0xeb0b015f);                          /* cmp x10,x11 */
    check(a,HS,FAULT_BOUNDS,in.line);
    emit(a,0x9100612b);                          /* add x11,x9,#24 */
    emit(a,0xf82a7960);                          /* str x0,[x11,x10,lsl #3] */
    mov(a,0,9);
    jump(a,&done,false);
    mark(a,&slow);
    store(a,base+2);
    primitive(a,in,base);
    mark(a,&done);
}

// d0 and d1 are temporary. The integer cache holds the raw double bits.
static void floating(Arm *a,Insn in,int top) {
    if (in.a==CX_FNEG) {
        emit(a,0xd2410000);                          /* eor x0,x0,#1<<63 */
        return;
    }
    if (in.a==CX_FLOAT) {
        emit(a,0x9e620000);                          /* scvtf d0,x0 */
        emit(a,0x9e660000);
        return;
    }
    load(a,9,top-1);
    emit(a,0x9e670120);                              /* fmov d0,x9 */
    emit(a,0x9e670001);                              /* fmov d1,x0 */
    if (in.a>=CX_FEQ) {
        static const unsigned cc[]={EQ,NE,LT,LE,GT,GE};
        emit(a,0x1e612000);                          /* fcmp d0,d1 */
        emit(a,0x9a9f07e0|((cc[in.a-CX_FEQ]^1)<<12));
        return;
    }
    if (in.a==CX_FDIV) {
        emit(a,0x1e602028);                          /* fcmp d1,#0 */
        check(a,EQ,FAULT_ZERO,in.line);
    }
    static const uint32_t codes[]={0x1e612800,0x1e613800,0x1e610800,0x1e611800};
    emit(a,codes[in.a-CX_FADD]);
    emit(a,0x9e660000);                              /* fmov x0,d0 */
    emit(a,0xd374f809);                              /* ubfx x9,x0,#52,#11 */
    emit(a,0xf11ffd3f);                              /* cmp x9,#2047 */
    check(a,EQ,FAULT_FLOAT,in.line);
}

static void function(Arm *a,const Program *p,int k) {
    const Function *f=&p->funcs[k];
    a->pc=allocate(a,f->count,sizeof(Label));
    for (int j=0;j<f->count;j++) {
        Insn in=f->code[j];
        if (in.depth>=0 && (in.op==OP_JMP || in.op==OP_JZ || in.op==OP_JNZ))
            a->pc[in.a].live=true;
    }
    mark(a,&a->func[k]);
    prologue(a,f);
    bool cached=false;
    for (int j=0;j<f->count;j++) {
        Insn in=f->code[j];
        if (in.depth<0) continue;
        int top=f->nlocals+in.depth-1;
        if (a->pc[j].live) {
            if (cached) store(a,top);
            cached=false;
            mark(a,&a->pc[j]);
        }
        bool next=j+1<f->count && !a->pc[j+1].live;
        Opcode op=next ? f->code[j+1].op : OP_COUNT;
        if (in.op==OP_CONST && in.imm>0 && (op==OP_DIV || op==OP_MOD)) {
            if (!cached) load(a,0,top);
            constant_div(a,(uint64_t)in.imm,op==OP_MOD);
            cached=true;
            j++;
            continue;
        }
        /* Fold an adjacent constant or local into the arithmetic operation.
           The right operand has no side effects, so x9 can hold the left. */
        if ((in.op==OP_CONST || in.op==OP_LOAD) && op>=OP_ADD && op<=OP_MUL) {
            if (cached) mov(a,9,0); else load(a,9,top);
            if (in.op==OP_CONST) imm(a,0,(uint64_t)in.imm); else load(a,0,in.a);
            binary(a,f->code[++j]);
            cached=true;
            continue;
        }
        switch (in.op) {
        case OP_CONST: case OP_LOAD:
            if (cached) store(a,top);
            if (in.op==OP_CONST) imm(a,0,(uint64_t)in.imm);
            else load(a,0,in.a);
            cached=true;
            break;
        case OP_STORE:
            if (!cached) load(a,0,top);
            store(a,in.a);
            cached=false;
            break;
        case OP_DROP: cached=false; break;
        case OP_DUP:
            if (!cached) load(a,0,top); else store(a,top);
            cached=true;
            break;
        case OP_NEG:
            if (!cached) load(a,0,top);
            emit(a,0xeb0003e0);
            check(a,VS,FAULT_OVERFLOW,in.line);
            cached=true;
            break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
            if (!cached) load(a,0,top);
            load(a,9,top-1);
            binary(a,in);
            cached=true;
            break;
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: case OP_NOT: {
            static const unsigned flags[]={EQ,NE,LT,LE,GT,GE,EQ};
            unsigned cc=flags[in.op-OP_EQ];
            if (!cached) load(a,0,top);
            if (in.op==OP_NOT) emit(a,0xf100001f);
            else {
                load(a,9,top-1);
                emit(a,0xeb00013f);                /* cmp x9,x0 */
            }
            if (op==OP_JZ || op==OP_JNZ) {
                cond(a,cc^(op==OP_JZ),&a->pc[f->code[++j].a]);
                cached=false;
            } else {
                emit(a,0x9a9f07e0|((cc^1)<<12));   /* cset x0,cc */
                cached=true;
            }
            break;
        }
        case OP_JMP:
            if (cached) store(a,top);
            jump(a,&a->pc[in.a],false);
            cached=false;
            break;
        case OP_JZ: case OP_JNZ:
            if (!cached) load(a,0,top);
            emit(a,0xf100001f);
            cond(a,in.op==OP_JZ ? EQ : NE,&a->pc[in.a]);
            cached=false;
            break;
        case OP_CALL:
            if (cached) store(a,top);
            address(a,0,top+1-p->funcs[in.a].nargs);
            imm(a,1,in.line);
            jump(a,&a->func[in.a],true);
            cached=true;
            break;
        case OP_RET:
            if (!cached) load(a,0,top);
            epilogue(a);
            cached=false;
            break;
        case OP_PEEK:
            if (in.b==CX_LEN_STR || in.b==CX_LEN_ARRAY) {
                if (cached) store(a,top);
            } else if (!cached) load(a,0,top);
            peek(a,in);
            cached=true;
            break;
        case OP_RT:
            if ((in.a>=CX_FADD && in.a<=CX_FNEG) || in.a==CX_FLOAT) {
                if (!cached) load(a,0,top);
                floating(a,in,top);
            } else if (in.a==CX_RETAIN) {
                if (!cached) load(a,0,top);
                emit(a,0xb4000080);              /* cbz x0,.+16 */
                emit(a,0xf9400009);              /* ldr x9,[x0] */
                emit(a,0x91000529);              /* add x9,x9,#1 */
                emit(a,0xf9000009);              /* str x9,[x0] */
            } else if (in.a==CX_SET) {
                if (!cached) load(a,0,top);
                set_item(a,in,top-2);
            } else {
                if (cached) store(a,top);
                primitive(a,in,top+1-in.b);
            }
            cached=true;
            break;
        default: fail(a,"unknown instruction");
        }
    }
    free(a->pc);
    a->pc=NULL;
}

static void reachable(Arm *a,const Program *p) {
    int *q=allocate(a,p->count,sizeof(int));
    int n=0;
    q[n++]=p->entry;
    a->func[p->entry].live=true;
    while (n) {
        const Function *f=&p->funcs[q[--n]];
        for (int j=0;j<f->count;j++) {
            Insn i=f->code[j];
            if (i.depth<0) continue;
            if (i.op==OP_RT && i.a>=CX_MAP_NEW) a->extended=true;
            if (i.op==OP_CALL && !a->func[i.a].live) {
                a->func[i.a].live=true;
                q[n++]=i.a;
            } else if (i.op==OP_RT && i.a==CX_STR) a->lit[i.imm]=1;
        }
    }
    free(q);
}

static int executable(Arm *a,FILE *out) {
    /* ADRP references in the embedded runtime require a page boundary.
       Map its zeroed writable globals separately, including on 64 KiB Linux. */
    pad(a,4096);
    uint32_t base=a->n;
    if (a->extended) bytes(a,rt_text,sizeof rt_text);
    else bytes(a,core_text,sizeof core_text);
    static const uint32_t core[]={CORE_cx_init,CORE_os_alloc,CORE_os_exit,CORE_cx_fail,CORE_cx_op};
    static const uint32_t offsets[]={RT_cx_init,RT_os_alloc,RT_os_exit,RT_cx_fail,RT_cx_op};
    for (int k=0;k<NHELPERS;k++) define(a,&a->helper[k],base+(a->extended ? offsets : core)[k]);
    enum { PAGE=65536 };
    uint32_t rw=(base+(a->extended ? RT_cox_rw_start : CORE_cox_rw_start))&~(PAGE-1u);
    Elf64_Ehdr h={
        .e_ident={ELFMAG0,ELFMAG1,ELFMAG2,ELFMAG3,ELFCLASS64,ELFDATA2LSB,EV_CURRENT},
        .e_type=ET_DYN,.e_machine=EM_AARCH64,.e_version=EV_CURRENT,
        .e_entry=a->entry,.e_phoff=sizeof h,.e_ehsize=sizeof h,
        .e_phentsize=sizeof(Elf64_Phdr),.e_phnum=3
    };
    Elf64_Phdr ph[]={
        {.p_type=PT_LOAD,.p_flags=PF_R|PF_X,.p_filesz=a->n,.p_memsz=a->n,.p_align=PAGE},
        {.p_type=PT_LOAD,.p_flags=PF_R|PF_W,.p_vaddr=rw,.p_paddr=rw,
         .p_memsz=base+(a->extended ? RT_cox_rw_end : CORE_cox_rw_end)-rw,.p_align=PAGE},
        {.p_type=PT_GNU_STACK,.p_flags=PF_R|PF_W,.p_align=16}
    };
    memcpy(a->buf,&h,sizeof h);
    memcpy(a->buf+sizeof h,ph,sizeof ph);
    memcpy(a->buf+232,"COX-ELF1",8);
    return fwrite(a->buf,1,a->n,out)==a->n;
}
static int generate(Arm *a,const Program *p,FILE *out,bool object) {
    if (setjmp(a->error)) return 0;
    a->func=allocate(a,p->count,sizeof(Label));
    a->lit=allocate(a,p->nliterals,sizeof(uint32_t));
    reachable(a,p);
    bytes(a,(const unsigned char[COX_HEADER]){0},COX_HEADER);
    for (int i=0;i<p->nliterals;i++) {
        if (!a->lit[i]) continue;
        pad(a,8);
        a->lit[i]=a->n;
        bytes(a,p->literals[i],8+*p->literals[i]);
    }
    pad(a,16);
    start(a,p->entry,object,p->object_symbol ? CX_EMBED_SLOTS : CX_STACK_SLOTS);
    for (int i=0;i<p->count;i++) if (a->func[i].live) function(a,p,i);
    int ok;
    if (object) {
        mark(a,&a->helper[FAIL]);
        emit(a,0x14000000);
        mark(a,&a->helper[OP]);
        emit(a,0x14000000);
        ok=object_write(out,1,p->object_symbol,a->buf,a->n,a->entry,a->helper[FAIL].pos,a->helper[OP].pos);
    } else ok=executable(a,out);
    if (!ok) fail(a,"write failed");
    return 1;
}
int arm64_emit(const Program *p, FILE *out, int object) {
    Arm a={0};
    int ok=generate(&a,p,out,object);
    free(a.pc); free(a.func); free(a.lit); free(a.buf);
    return ok;
}
