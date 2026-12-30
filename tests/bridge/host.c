#include "embed.h"
#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <threads.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ENTRY(name) extern Value cox_export_##name(Value *)
ENTRY(add); ENTRY(okay); ENTRY(greet); ENTRY(describe); ENTRY(now); ENTRY(divide);
ENTRY(readByte); ENTRY(echo); ENTRY(forbidden); ENTRY(adjust); ENTRY(tap); ENTRY(delays);
ENTRY(scaleBy); ENTRY(sampleAt);
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "Native export check failed at %d: %s\n",__LINE__,#cond); abort(); } } while(0)
#define INT(n) ((CxArg){CX_ABI_INT,(n),NULL,0})
#define BOOL(b) ((CxArg){CX_ABI_BOOL,(b),NULL,0})
#define STR(s) ((CxArg){CX_ABI_STR,0,(s),sizeof(s)-1})
#define CALL(s,n,...) cx_invoke(cox_export_##s,n,(CxArg[]){__VA_ARGS__},&r)
#define SAME(v,s) check_bytes(v,s,sizeof(s)-1)
static void check_bytes(Value v, const char *bytes, size_t len){
    size_t size = 0;
    const char *data = cx_bytes(v, &size);
    CHECK(len==size); CHECK(!len || !memcmp(bytes,data,len));
}
static void check_floats(void){
    CxResult r;
    const double invalid[] = {NAN, INFINITY, -INFINITY};
    for(size_t i=0; i<sizeof invalid / sizeof *invalid; i++){
        CHECK(!CALL(sampleAt,2,STR("invalid"),cx_float_arg(invalid[i])));
        CHECK(strstr(r.error,"non-finite float argument") && !r.blocks);
        cx_dispose(&r);
    }
    CHECK(!CALL(scaleBy,2,cx_float_arg(DBL_MAX),cx_float_arg(2.0)));
    CHECK(strstr(r.error,"float overflow")); cx_dispose(&r);
    CHECK(CALL(scaleBy,2,cx_float_arg(-2.5),cx_float_arg(0.25)));
    CHECK(cx_float_value(r.value)==-0.625); cx_dispose(&r);
    const double samples[] = {0.0, -0.0, 0.1, -2.125, DBL_TRUE_MIN, DBL_MAX};
    for(size_t i=0; i<sizeof samples / sizeof *samples; i++){
        CHECK(CALL(sampleAt,2,STR("sample"),cx_float_arg(samples[i])));
        SAME(cx_field(r.value,0),"sample");
        double value = cx_float_value(cx_field(r.value,1));
        CHECK(!memcmp(&value,&samples[i],sizeof value));
        CHECK(cx_field(r.value,2)==(value>0.0));
        cx_dispose(&r);
    }
}
static int run_parallel(void *v){
    CxResult r;
    int offset=*(int *)v;
    for(int i=0; i<100; i++){
        int n=i+offset;
        CHECK(CALL(describe,3,STR("São\0🚲"),INT(n),BOOL(n%2)));
        CHECK(cx_field(r.value,1)==(Value)n*(n+1)/2);
        CHECK(cx_field(r.value,2)==(Value)(n%2));
        SAME(cx_field(r.value,0),"São\0🚲!");
        cx_dispose(&r);
        CHECK(!CALL(divide,2,INT(1),INT(0)) && strstr(r.error,"division by zero"));
        cx_dispose(&r);
        CHECK(CALL(echo,1,STR("🍋\0ß"))); SAME(r.value,"🍋\0ß"); cx_dispose(&r);
    }
    return 0;
}
int main(void){
    CxResult r;
    check_floats();
    CHECK(cx_invoke(cox_export_now,0,NULL,&r) && r.value==42); cx_dispose(&r);
    CHECK(CALL(add,2,INT(INT64_MAX),INT(INT64_MIN)) && r.value==UINT64_MAX); cx_dispose(&r);
    CHECK(!CALL(add,2,INT(INT64_MAX),INT(1)) && strstr(r.error,"integer overflow")); cx_dispose(&r);
    CHECK(CALL(okay,1,BOOL(0)) && r.value==1); cx_dispose(&r);
    CHECK(CALL(greet,1,STR("A\0B"))); SAME(r.value,"Hello, A\0B"); cx_dispose(&r);
    CHECK(CALL(readByte,2,STR("A\0B"),INT(1)) && r.value==0); cx_dispose(&r);
    CHECK(!CALL(readByte,2,STR("A\0B"),INT(3)) && strstr(r.error,"index out of bounds")); cx_dispose(&r);
    CHECK(!cx_invoke(cox_export_forbidden,0,NULL,&r) && strstr(r.error,"I/O")); cx_dispose(&r);
    CHECK(!CALL(describe,3,STR("recursive"),INT(1000000),BOOL(0)) && strstr(r.error,"stack overflow")); cx_dispose(&r);
    CHECK(CALL(adjust,2,INT(300),INT(10)) && r.value==300); cx_dispose(&r);
    CHECK(CALL(adjust,2,INT(42),INT(-15)) && r.value==30); cx_dispose(&r);
    CHECK(!CALL(adjust,2,INT(0),INT(1))); cx_dispose(&r);
    CHECK(CALL(tap,4,INT(3500),INT(3000),INT(90),STR("500,320,500,660")));
    CHECK(cx_field(r.value,0)==120 && cx_field(r.value,1)==3500 && cx_field(r.value,3)==6 && cx_field(r.value,4)==1);
    SAME(cx_field(r.value,2),"500,500,320,500,660"); cx_dispose(&r);
    CHECK(CALL(delays,2,INT(120),INT(0)));
    SAME(cx_field(r.value,0),"500"); SAME(cx_field(r.value,1),"250");
    SAME(cx_field(r.value,2),"125"); SAME(cx_field(r.value,3),"62.5"); cx_dispose(&r);
    CHECK(CALL(delays,2,INT(120),INT(2)));
    SAME(cx_field(r.value,0),"333.3"); SAME(cx_field(r.value,1),"166.7"); cx_dispose(&r);
    int ids[6]; thrd_t workers[6];
    for(int i=0; i<6; i++){
        ids[i]=i;
        CHECK(thrd_create(&workers[i],run_parallel,&ids[i])==thrd_success);
    }
    for(int i=0; i<6; i++) CHECK(thrd_join(workers[i],NULL)==thrd_success);
    puts("All 14 exports passed native host checks including binary64, six concurrent workers, traps, mixed UTF-8 + NUL and Tempo records.");
    return 0;
}
