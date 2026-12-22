; REQUIRES: x86-registered-target
; RUN: rm -rf %t && split-file %s %t

; 32-bit Win32 PE/COFF: level 0 (-O0) and level 3 (-O2), IR + object emission.
; RUN: %clang_cc1 -triple i686-pc-windows-msvc -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=0 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=0 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=0 \
; RUN:   -emit-llvm -o %t/win32_l0.ll %t/common32.ll
; RUN: FileCheck %s --check-prefix=IR32 --input-file=%t/win32_l0.ll
; RUN: FileCheck %s --check-prefix=NEG32 --input-file=%t/win32_l0.ll
; RUN: %clang_cc1 -triple i686-pc-windows-msvc -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=0 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=0 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=0 \
; RUN:   -emit-obj -o %t/win32_l0.obj %t/common32.ll
; RUN: %clang_cc1 -triple i686-pc-windows-msvc -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/win32_l3.ll %t/common32.ll
; RUN: FileCheck %s --check-prefixes=IR32,ENH32 --input-file=%t/win32_l3.ll
; RUN: FileCheck %s --check-prefix=NEG32 --input-file=%t/win32_l3.ll
; RUN: %clang_cc1 -triple i686-pc-windows-msvc -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-obj -o %t/win32_l3.obj %t/common32.ll

; Enabling another pass alone still runs IndirectCall/IndirectGlobalVariable
; doInitialization(); verify it succeeds on 32-bit targets.
; RUN: %clang_cc1 -triple i686-pc-windows-msvc -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-fla -emit-obj -o %t/win32_fla.obj %t/common32.ll

; 32-bit ELF (i686-unknown-linux-gnu): level 3 (-O2) IR, object, and asm.
; RUN: %clang_cc1 -triple i686-unknown-linux-gnu -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/elf32_l3.ll %t/common32.ll
; RUN: FileCheck %s --check-prefixes=IR32,ENH32 --input-file=%t/elf32_l3.ll
; RUN: FileCheck %s --check-prefix=NEG32 --input-file=%t/elf32_l3.ll
; RUN: %clang_cc1 -triple i686-unknown-linux-gnu -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-obj -o %t/elf32_l3.o %t/common32.ll
; RUN: %clang_cc1 -triple i686-unknown-linux-gnu -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -S -o %t/elf32_l3.s %t/common32.ll
; RUN: FileCheck %s --check-prefix=ASM32 --input-file=%t/elf32_l3.s

; 32-bit ARM and Thumb (explicit 32-bit DataLayout, no ARM backend needed for
; -emit-llvm): verify non-negative even PtrEncKey (bit 0 clear for Thumb).
; RUN: %clang_cc1 -triple armv7a-linux-androideabi -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/arm32_l3.ll %t/arm32.ll
; RUN: FileCheck %s --check-prefixes=IR32,ENH32 --input-file=%t/arm32_l3.ll
; RUN: FileCheck %s --check-prefixes=NEG32,NEG-ARM32 --input-file=%t/arm32_l3.ll
; RUN: %clang_cc1 -triple thumbv7-linux-androideabi -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/thumb32_l3.ll %t/arm32.ll
; RUN: FileCheck %s --check-prefixes=IR32,ENH32 --input-file=%t/thumb32_l3.ll
; RUN: FileCheck %s --check-prefixes=NEG32,NEG-ARM32 \
; RUN:   --input-file=%t/thumb32_l3.ll

; WebAssembly (wasm32 & wasm64): PtrEncKey must be 0 so ptrtoint has no addend.
; RUN: %clang_cc1 -triple wasm32-unknown-unknown -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/wasm32_l3.ll %t/wasm32.ll
; RUN: FileCheck %s --check-prefix=WASM32 --input-file=%t/wasm32_l3.ll
; RUN: %clang_cc1 -triple wasm64-unknown-unknown -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/wasm64_l3.ll %t/wasm64.ll
; RUN: FileCheck %s --check-prefix=WASM64 --input-file=%t/wasm64_l3.ll

; 64-bit ELF regression check: 64-bit targets keep i64 page tables intact.
; RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-llvm -o %t/elf64_l3.ll %t/common64.ll
; RUN: FileCheck %s --check-prefix=IR64 --input-file=%t/elf64_l3.ll
; RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -Wno-override-module -O2 \
; RUN:   -mllvm -irobf-indbr -mllvm -level-indbr=3 \
; RUN:   -mllvm -irobf-icall -mllvm -level-icall=3 \
; RUN:   -mllvm -irobf-indgv -mllvm -level-indgv=3 \
; RUN:   -emit-obj -o %t/elf64_l3.o %t/common64.ll

; IR32-DAG: _IndirectGVs_objects" = internal global [{{[0-9]+}} x i32]
; IR32-DAG: _IndirectCallee_objects" = internal global [{{[0-9]+}} x i32]
; IR32-DAG: _IndirectBr_objects" = internal global [{{[0-9]+}} x i32]

; ENH32-DAG: _IndirectGVs_enhanced_page_table_0" = private constant [{{[0-9]+}} x i32]
; ENH32-DAG: _IndirectCallee_enhanced_page_table_0" = private constant [{{[0-9]+}} x i32]
; ENH32-DAG: _IndirectBr_enhanced_page_table_0" = private constant [{{[0-9]+}} x i32]

; IR32-LABEL: define i32 @caller(
; IR32: inttoptr i32 {{.*}} to ptr
; IR32: indirectbr ptr

; Dedicated negative-only FileCheck prefixes scan the entire [0, EOF) output.
; NEG32-NOT: _objects" = internal global [{{[0-9]+}} x i64]
; NEG32-NOT: to i32), i32 -
; NEG32-NOT: llvm.ptrauth.sign
; NEG-ARM32-NOT: to i32), i32 {{-?[0-9]*[13579]}})

; ASM32-LABEL: caller:

; WASM32-DAG: _IndirectGVs_objects" = internal global [1 x i32] [i32 ptrtoint (ptr @ext_g1 to i32)]
; WASM32-DAG: _IndirectCallee_objects" = internal global [1 x i32] [i32 ptrtoint (ptr @ext_callee1 to i32)]

; WASM64-DAG: _IndirectGVs_objects" = internal global [1 x i64] [i64 ptrtoint (ptr @ext_g1 to i64)]
; WASM64-DAG: _IndirectCallee_objects" = internal global [1 x i64] [i64 ptrtoint (ptr @ext_callee1 to i64)]

; IR64-DAG: _IndirectGVs_objects" = internal global [{{[0-9]+}} x i64]
; IR64-DAG: _IndirectCallee_objects" = internal global [{{[0-9]+}} x i64]
; IR64-DAG: _IndirectBr_objects" = internal global [{{[0-9]+}} x i64]
; IR64-LABEL: define i32 @caller(
; IR64: inttoptr i64 {{.*}} to ptr
; IR64: indirectbr ptr

;--- common32.ll
@ext_g1 = external global i32, align 4
@ext_g2 = external global i32, align 4
@local_g = internal global i32 7, align 4

declare i32 @ext_callee1(i32)
declare i32 @ext_callee2(i32)

define internal i32 @local_helper(i32 %x) noinline {
entry:
  %cmp = icmp sgt i32 %x, 0
  br i1 %cmp, label %pos, label %neg
pos:
  %v1 = load i32, ptr @local_g, align 4
  %r1 = call i32 @ext_callee1(i32 %v1)
  %cmp2 = icmp sgt i32 %r1, 10
  br i1 %cmp2, label %big, label %done
big:
  %r1b = call i32 @ext_callee2(i32 %r1)
  br label %done
neg:
  %v2 = load i32, ptr @ext_g2, align 4
  %r2 = call i32 @ext_callee2(i32 %v2)
  br label %done
done:
  %res = phi i32 [ %r1, %pos ], [ %r1b, %big ], [ %r2, %neg ]
  ret i32 %res
}

define i32 @caller(i32 %a, i32 %b) {
entry:
  %g1 = load i32, ptr @ext_g1, align 4
  %g2 = load i32, ptr @ext_g1, align 4
  %sum = add i32 %g1, %g2
  %cond = icmp slt i32 %a, %b
  br i1 %cond, label %then, label %else
then:
  %c1 = call i32 @ext_callee1(i32 %sum)
  %c2 = call i32 @ext_callee1(i32 %c1)
  %h1 = call i32 @local_helper(i32 %c2)
  store i32 %h1, ptr @ext_g2, align 4
  %cond2 = icmp sgt i32 %h1, 0
  br i1 %cond2, label %extra, label %exit
extra:
  %c4 = call i32 @ext_callee2(i32 %h1)
  br label %exit
else:
  %c3 = call i32 @ext_callee2(i32 %a)
  %h2 = call i32 @local_helper(i32 %c3)
  store i32 %h2, ptr @local_g, align 4
  br label %exit
exit:
  %ret = phi i32 [ %h1, %then ], [ %c4, %extra ], [ %h2, %else ]
  ret i32 %ret
}

;--- arm32.ll
target datalayout = "e-m:e-p:32:32-Fi8-i64:64-v128:64:128-a:0:32-n32-S64"

@ext_g1 = external global i32, align 4
@ext_g2 = external global i32, align 4
@local_g = internal global i32 7, align 4

declare i32 @ext_callee1(i32)
declare i32 @ext_callee2(i32)

define internal i32 @local_helper(i32 %x) noinline {
entry:
  %cmp = icmp sgt i32 %x, 0
  br i1 %cmp, label %pos, label %neg
pos:
  %v1 = load i32, ptr @local_g, align 4
  %r1 = call i32 @ext_callee1(i32 %v1)
  %cmp2 = icmp sgt i32 %r1, 10
  br i1 %cmp2, label %big, label %done
big:
  %r1b = call i32 @ext_callee2(i32 %r1)
  br label %done
neg:
  %v2 = load i32, ptr @ext_g2, align 4
  %r2 = call i32 @ext_callee2(i32 %v2)
  br label %done
done:
  %res = phi i32 [ %r1, %pos ], [ %r1b, %big ], [ %r2, %neg ]
  ret i32 %res
}

define i32 @caller(i32 %a, i32 %b) {
entry:
  %g1 = load i32, ptr @ext_g1, align 4
  %g2 = load i32, ptr @ext_g1, align 4
  %sum = add i32 %g1, %g2
  %cond = icmp slt i32 %a, %b
  br i1 %cond, label %then, label %else
then:
  %c1 = call i32 @ext_callee1(i32 %sum)
  %c2 = call i32 @ext_callee1(i32 %c1)
  %h1 = call i32 @local_helper(i32 %c2)
  store i32 %h1, ptr @ext_g2, align 4
  %cond2 = icmp sgt i32 %h1, 0
  br i1 %cond2, label %extra, label %exit
extra:
  %c4 = call i32 @ext_callee2(i32 %h1)
  br label %exit
else:
  %c3 = call i32 @ext_callee2(i32 %a)
  %h2 = call i32 @local_helper(i32 %c3)
  store i32 %h2, ptr @local_g, align 4
  br label %exit
exit:
  %ret = phi i32 [ %h1, %then ], [ %c4, %extra ], [ %h2, %else ]
  ret i32 %ret
}

;--- wasm32.ll
target datalayout = "e-m:e-p:32:32-p10:8:8-p20:8:8-i64:64-i128:128-n32:64-S128-ni:1:10:20"

@ext_g1 = external global i32, align 4
declare i32 @ext_callee1(i32)

define i32 @caller(i32 %a) {
entry:
  %g = load i32, ptr @ext_g1, align 4
  %c = call i32 @ext_callee1(i32 %g)
  %r = add i32 %c, %a
  ret i32 %r
}

;--- wasm64.ll
target datalayout = "e-m:e-p:64:64-p10:8:8-p20:8:8-i64:64-i128:128-n32:64-S128-ni:1:10:20"

@ext_g1 = external global i32, align 4
declare i32 @ext_callee1(i32)

define i32 @caller(i32 %a) {
entry:
  %g = load i32, ptr @ext_g1, align 4
  %c = call i32 @ext_callee1(i32 %g)
  %r = add i32 %c, %a
  ret i32 %r
}

;--- common64.ll
@ext_g1 = external global i32, align 4
@ext_g2 = external global i32, align 4

declare i32 @ext_callee1(i32)
declare i32 @ext_callee2(i32)

define i32 @caller(i32 %a, i32 %b) {
entry:
  %g1 = load i32, ptr @ext_g1, align 4
  %cond = icmp slt i32 %a, %b
  br i1 %cond, label %then, label %else
then:
  %c1 = call i32 @ext_callee1(i32 %g1)
  store i32 %c1, ptr @ext_g2, align 4
  br label %exit
else:
  %c2 = call i32 @ext_callee2(i32 %a)
  store i32 %c2, ptr @ext_g1, align 4
  br label %exit
exit:
  %ret = phi i32 [ %c1, %then ], [ %c2, %else ]
  ret i32 %ret
}
